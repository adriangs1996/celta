#include "jobs.h"
#include "cache.h"
#include "wire.h"
#include <dlfcn.h>
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/FileUtilities.h"
#include "llvm/Support/Format.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/LineIterator.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/ThreadPool.h"
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>

namespace celta {
namespace jobs {
using namespace llvm;
namespace fs = sys::fs;
using Clock = std::chrono::steady_clock;
std::unique_ptr<MemoryBuffer> exportPlan(StringRef ninja, StringRef tool, ArrayRef<Job> jobs = {}) {
  SmallString<128> path;
  if (auto ec = fs::createTemporaryFile("celta-build", "txt", path)) {
    errs() << "celta: " << ec.message() << '\n';
    return {};
  }
  FileRemover remove(path);
  SmallVector<StringRef> args{ninja, "-t", tool};
  if (tool == "compdb-targets")
    args.push_back("-x");
  args.push_back("all");
  // Ninja may omit the primary output's label when only a byproduct is used.
  for (auto &job : jobs)
    args.push_back(job.output);
  if (sys::ExecuteAndWait(ninja, args, std::nullopt,
                          {std::nullopt, StringRef(path), std::nullopt})) {
    errs() << "celta: ninja -t " << tool << " failed\n";
    return {};
  }
  auto text = MemoryBuffer::getFile(path);
  if (!text) {
    errs() << "celta: " << text.getError().message() << '\n';
    return {};
  }
  return std::move(*text);
}

bool readCommands(MemoryBuffer &text, StringRef compiler, std::vector<Job> &jobs) {
  auto database = json::parse(text.getBuffer());
  if (!database) {
    logAllUnhandledErrors(database.takeError(), errs(), "celta: ");
    return false;
  }
  auto *entries = database->getAsArray();
  if (!entries || entries->empty())
    return false;
  for (auto &entry : *entries) {
    auto *object = entry.getAsObject();
    if (!object)
      return false;
    auto output = object->getString("output");
    auto command = object->getString("command");
    if (!output || output->empty() || !command || command->empty())
      return false;
    auto &job = jobs.emplace_back();
    job.output = output->str();
    job.command = command->str();
    auto args = commandArgs(*command);
    // Celta.cmake can repeat the active SDK in CMake's compiler launcher.
    if (args.size() > 2 && args[0] == "env")
      if (auto *sdk = std::getenv("CELTA_LLVM_ROOT");
          sdk && args[1] == std::string("CELTA_LLVM_ROOT=") + sdk)
        args.erase(args.begin(), args.begin() + 2);
    // Keep compound shell commands, other compilers and links in their own processes.
    if (args.size() > 2 && args[1] == "cc" && args[0] == compiler &&
        command->find_first_of("|&;$<>*?[]()~#`\n") == StringRef::npos &&
        is_contained(args, "-c") && !is_contained(args, "-fcelta-index") &&
        StringRef(args.back()).ends_with(".c") && output->ends_with(".o")) {
      job.kind = Object;
      args.erase(args.begin());
      job.args = std::move(args);
    } else if (is_contained(args, "cc") && !is_contained(args, "-c"))
      job.kind = Link;
    else if (output->ends_with(".o"))
      job.kind = Object;
  }
  return true;
}

// Ninja's DOT export has both file nodes and rule nodes. A rule with one input
// and one output can also be represented by a single labelled arrow.
bool readEdges(MemoryBuffer &text, std::vector<Job> &jobs) {
  struct Node {
    bool rule = false, action = false, visiting = false, done = false;
    std::vector<Node *> inputs;
    std::set<size_t> producers;
  };
  StringMap<Node> graph;
  StringMap<Node *> files;
  for (line_iterator it(text); !it.is_at_end(); ++it) {
    StringRef line = *it;
    if (!line.starts_with("\""))
      continue;
    SmallVector<StringRef, 6> fields;
    line.split(fields, '"');
    if (fields.size() != 5 && fields.size() != 7)
      return false;
    auto &node = graph[fields[1]];
    if (fields[2] == " -> ") {
      auto &target = graph[fields[3]];
      target.inputs.push_back(&node);
      if (fields.size() == 7 && fields[5].trim() != "phony")
        target.action = true;
    } else if (fields[2] == " [label=") {
      node.rule = fields[4].contains("shape=ellipse");
      if (node.rule && fields[3] != "phony")
        node.action = true;
      if (!node.rule && !files.try_emplace(fields[3], &node).second)
        return false;
    } else
      return false;
  }
  std::vector<Node *> rules;
  for (auto [index, job] : enumerate(jobs)) {
    Node *node = files.lookup(job.output);
    if (!node || node->inputs.size() != 1)
      return false;
    // All secondary outputs must wait for the same producer.
    if (node->inputs.front()->rule)
      node = node->inputs.front();
    if (!node->action || !node->producers.empty())
      return false;
    node->producers.insert(index);
    rules.push_back(node);
  }
  // compdb-targets skips rules without inputs. Never silently omit a command.
  for (auto &entry : graph)
    if (entry.second.action && entry.second.producers.empty())
      return false;
  auto resolve = [&](auto &self, Node &node) -> bool {
    if (node.visiting)
      return false;
    if (node.done)
      return true;
    node.visiting = true;
    std::set<size_t> inputs;
    for (auto *input : node.inputs) {
      if (!self(self, *input))
        return false;
      inputs.insert(input->producers.begin(), input->producers.end());
    }
    if (node.producers.empty())
      node.producers = std::move(inputs);
    else
      jobs[*node.producers.begin()].inputs = std::move(inputs);
    node.visiting = false;
    node.done = true;
    return true;
  };
  return all_of(rules, [&](Node *node) { return resolve(resolve, *node); });
}

// Count each link once, even when it names both an archive and its members.
bool shareNativeObjects(std::vector<Job> &jobs, ArrayRef<StringRef> keepThin) {
  std::vector<unsigned> links(jobs.size());
  for (auto &job : jobs) {
    if (job.kind != Link || job.keep)
      continue;
    std::set<size_t> objects;
    for (auto i : job.inputs) {
      if (StringRef(jobs[i].output).ends_with(".a"))
        objects.insert(jobs[i].inputs.begin(), jobs[i].inputs.end());
      else if (jobs[i].kind == Object)
        objects.insert(i);
    }
    for (auto i : objects)
      ++links[i];
  }
  for (auto archive : keepThin) {
    auto it = find_if(jobs, [&](const Job &job) { return job.output == archive; });
    if (it == jobs.end()) {
      errs() << "celta: unknown archive in --keep-thin: " << archive << '\n';
      return false;
    }
    for (auto i : it->inputs)
      links[i] = 0;
  }
  size_t count = 0;
  for (auto [i, job] : enumerate(jobs)) {
    auto &args = job.args;
    if (links[i] < 2 || !is_contained(args, "-flto=thin"))
      continue;
    // CFI and whole-program instrumentation require bitcode at every link.
    if (any_of(args, [](StringRef arg) {
          return arg.contains("cfi") || arg.contains("whole-program") ||
                 arg.starts_with("-fsanitize=type") || arg.contains("lto-unit") ||
                 (arg.contains("lto") && arg.starts_with("-f") && arg != "-flto=thin") ||
                 arg == "-Xclang" || arg.starts_with("@");
        }))
      continue;
    llvm::erase(args, "-flto=thin");
    ++count;
  }
  outs() << count << " shared native objects\n";
  return true;
}

// Only reuse a requested plain C header with identical flags, before any
// generated inputs. The tail is CMake's per-source dependency and output list.
size_t precompile(std::vector<Job> &jobs, StringRef header, StringRef root) {
  std::map<Args, std::vector<size_t>> groups;
  for (auto [i, job] : enumerate(jobs)) {
    auto &args = job.args;
    if (job.kind != Object || !job.inputs.empty() || args.size() < 8 || !StringRef(args.back()).ends_with(".c"))
      continue;
    auto tail = args.end() - 4;
    if (tail[0] != "-o" || tail[1] != job.output || tail[2] != "-c")
      continue;
    if (root.empty()) {
      if (args.size() < 12 || tail[-5] != "-MD" || tail[-4] != "-MT" || tail[-2] != "-MF")
        continue;
      tail -= 5;
    }
    auto include = std::find(args.begin(), tail, "-include");
    if (include == tail || include + 1 == tail ||
        (include[1] != header && !fs::equivalent(include[1], header)) ||
        std::find(include + 2, tail, "-include") != tail || is_contained(args, "-include-pch"))
      continue;
    groups[Args(args.begin(), tail)].push_back(i);
  }
  size_t count = 0;
  for (auto &[flags, members] : groups) {
    if (members.size() < 4)
      continue;
    size_t index = jobs.size();
    auto &pch = jobs.emplace_back();
    pch.kind = Object;
    pch.output = ".celta-pch/" + std::to_string(count++) + ".pch";
    if (!root.empty()) {
      // Adding another group must not invalidate previously built headers.
      Writer key;
      key(flags);
      pch.output = (root + "/.celta-pch/" + digest(key.data) + ".pch").str();
      pch.selected = false;
      pch.outputs = {pch.output};
      pch.files = {header.str()};
    }
    pch.args = flags;
    auto include = llvm::find(pch.args, "-include");
    size_t offset = include - pch.args.begin();
    pch.args.erase(include, include + 2);
    pch.args.insert(pch.args.end(), {"-x", "c-header", flags[offset + 1], "-c", "-o", pch.output});
    for (auto i : members) {
      jobs[i].args[offset] = "-include-pch";
      jobs[i].args[offset + 1] = pch.output;
      jobs[i].inputs.insert(index);
      jobs[i].files.push_back(pch.output);
    }
  }
  return count;
}

int schedule(std::vector<Job> &jobs, unsigned workers, function_ref<int(size_t)> current,
             function_ref<int(size_t, unsigned)> run) {
  auto library = (sys::path::parent_path(programPath()) + "/celta-plan.so").str();
  void *engine = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!engine) {
    errs() << "celta: " << dlerror() << '\n';
    return 1;
  }
  auto entry = reinterpret_cast<decltype(&celta_schedule)>(dlsym(engine, "celta_schedule"));
  if (!entry) {
    errs() << "celta: missing celta_schedule in " << library << '\n';
    dlclose(engine);
    return 1;
  }
  struct Context {
    unsigned workers;
    std::vector<Job> &jobs;
    BuildJob *plan;
    decltype(current) check;
    decltype(run) perform;
  } context{workers, jobs, nullptr, current, run};
  std::vector<BuildJob> plan;
  std::vector<std::vector<size_t>> edges;
  for (auto &job : jobs) {
    auto &inputs = edges.emplace_back(job.inputs.begin(), job.inputs.end());
    plan.push_back({job.output.c_str(), inputs.data(), inputs.size(), 0, job.kind, job.selected});
  }
  context.plan = plan.data();
  BuildDriver api{CELTA_PLAN_VERSION, sizeof(BuildDriver), &context, plan.data(), plan.size(),
    [](void *driver, void (*worker)(void *, unsigned), void *state) {
      auto &context = *static_cast<Context *>(driver);
      for (auto [i, job] : enumerate(context.jobs))
        job.priority = context.plan[i].priority;
      auto strategy = hardware_concurrency(context.workers);
      strategy.Limit = true;
      DefaultThreadPool pool(strategy);
      for (unsigned i = 0; i < pool.getMaxConcurrency(); ++i)
        pool.async([=] { worker(state, i); });
      pool.wait();
    },
    [](void *driver, size_t i) { return static_cast<Context *>(driver)->check(i); },
    [](void *driver, size_t i, unsigned worker) {
      return static_cast<Context *>(driver)->perform(i, worker);
    }};
  int result = entry(&api);
  dlclose(engine);
  return result;
}

bool fresh(StringRef output) {
  if (sys::path::is_absolute(output) || fs::exists(output))
    return false;
  for (auto path = output; !path.empty(); path = sys::path::parent_path(path))
    if (sys::path::filename(path) == ".." || fs::is_symlink_file(path))
      return false;
  return true;
}

int execute(std::vector<Job> &jobs, unsigned workers, Clock::time_point start,
            function_ref<int(ArrayRef<std::string>)> compile) {
  auto run = [&](const Job &job) {
    auto parent = sys::path::parent_path(job.output);
    if (!parent.empty())
      if (auto ec = fs::create_directories(parent)) {
        errs() << "celta: " << parent << ": " << ec.message() << '\n';
        return false;
      }
    int status = job.args.empty() ? sys::ExecuteAndWait("/bin/sh", {"sh", "-c", job.command})
                                  : compile(job.args);
    return status == 0 && fs::is_regular_file(job.output);
  };
  auto progress = [&](StringRef output) {
    std::chrono::duration<double> elapsed = Clock::now() - start;
    outs() << format("%.3f s  ", elapsed.count()) << output << '\n';
    outs().flush();
  };
  std::mutex mutex;
  int result = schedule(jobs, workers, [](size_t) { return 0; }, [&](size_t i, unsigned) {
    auto &job = jobs[i];
    bool success = run(job);
    std::lock_guard lock(mutex);
    if (!success)
      errs() << "celta: build failed for " << job.output << '\n';
    else if (job.kind == Link)
      progress(job.output);
    return success ? 0 : 1;
  });
  if (result)
    return result;
  progress("all");
  return 0;
}
} // namespace jobs

using namespace jobs;

int buildProject(StringRef directory, StringRef compiler, StringRef header,
                 unsigned workers, bool sharedNative, llvm::ArrayRef<llvm::StringRef> keepThin,
                 function_ref<int(ArrayRef<std::string>)> compile) {
  auto start = Clock::now();
  SmallString<256> path;
  if (!header.empty() && (fs::real_path(header, path) || !fs::is_regular_file(path))) {
    errs() << "celta: cannot read header " << header << '\n';
    return 1;
  }
  if (auto ec = fs::set_current_path(directory)) {
    errs() << "celta: " << directory << ": " << ec.message() << '\n';
    return 1;
  }
  StringRef ninja, configured;
  auto cache = MemoryBuffer::getFile("CMakeCache.txt");
  if (cache)
    for (line_iterator it(**cache); !it.is_at_end(); ++it) {
      if (it->starts_with("CMAKE_MAKE_PROGRAM:"))
        ninja = it->split('=').second;
      if (it->starts_with("CMAKE_C_COMPILER:"))
        configured = it->split('=').second;
    }
  if (ninja.empty() || !fs::equivalent(configured, compiler) ||
      !fs::is_regular_file("build.ninja") || fs::exists(".ninja_log")) {
    errs() << "celta: expected a fresh CMake/Ninja build directory configured with this Celta\n";
    return 1;
  }
  auto commands = exportPlan(ninja, "compdb-targets");
  std::vector<Job> jobs;
  if (!commands || !readCommands(*commands, configured, jobs)) {
    errs() << "celta: invalid or empty Ninja command list\n";
    return 1;
  }
  auto graph = exportPlan(ninja, "graph", jobs);
  if (!graph || !readEdges(*graph, jobs)) {
    errs() << "celta: invalid or unsupported Ninja build graph\n";
    return 1;
  }
  size_t objects = count_if(jobs, [](const Job &job) { return !job.args.empty(); });
  for (auto &job : jobs)
    if (!fresh(job.output) || StringRef(job.output).starts_with(".celta-pch/")) {
      errs() << "celta: expected a new output inside the build directory: " << job.output << '\n';
      return 1;
    }
  if (sharedNative && !shareNativeObjects(jobs, keepThin))
    return 1;
  size_t headers = header.empty() ? 0 : precompile(jobs, path);
  if (headers && !fresh(".celta-pch")) {
    errs() << "celta: expected a new .celta-pch directory\n";
    return 1;
  }
  size_t links = count_if(jobs, [](const Job &job) { return job.kind == Link; });
  outs() << objects << " compilations, " << headers << " precompiled headers, " << links
         << " links\n";
  outs().flush();
  return execute(jobs, workers, start, compile);
}
} // namespace celta
