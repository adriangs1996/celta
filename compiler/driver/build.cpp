#include "build.h"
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
#include <condition_variable>
#include <cstdlib>
#include <map>
#include <mutex>
#include <queue>
#include <set>

namespace celta {
namespace {
using namespace llvm;
namespace fs = sys::fs;
using Clock = std::chrono::steady_clock;
using Args = std::vector<std::string>;

struct Job {
  std::string output, command;
  Args args;
  enum { Link, Tool, Object } kind = Tool;
  std::set<size_t> inputs;
  std::vector<size_t> users;
  size_t priority = SIZE_MAX;
};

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
      job.kind = Job::Object;
      args.erase(args.begin());
      job.args = std::move(args);
    } else if (is_contained(args, "cc") && !is_contained(args, "-c"))
      job.kind = Job::Link;
    else if (output->ends_with(".o"))
      job.kind = Job::Object;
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
    if (job.kind != Job::Link)
      continue;
    std::set<size_t> objects;
    for (auto i : job.inputs) {
      if (StringRef(jobs[i].output).ends_with(".a"))
        objects.insert(jobs[i].inputs.begin(), jobs[i].inputs.end());
      else if (jobs[i].kind == Job::Object)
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
size_t precompile(std::vector<Job> &jobs, StringRef header) {
  std::map<Args, std::vector<size_t>> groups;
  for (auto [i, job] : enumerate(jobs)) {
    auto &args = job.args;
    if (!job.inputs.empty() || args.size() < 12 || !StringRef(args.back()).ends_with(".c"))
      continue;
    auto tail = args.end() - 9;
    if (tail[0] != "-MD" || tail[1] != "-MT" || tail[3] != "-MF" || tail[5] != "-o" ||
        tail[6] != job.output || tail[7] != "-c")
      continue;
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
    pch.kind = Job::Object;
    pch.output = ".celta-pch/" + std::to_string(count++) + ".pch";
    pch.args = flags;
    auto include = llvm::find(pch.args, "-include");
    size_t offset = include - pch.args.begin();
    pch.args.erase(include, include + 2);
    pch.args.insert(pch.args.end(), {"-x", "c-header", flags[offset + 1], "-c", "-o", pch.output});
    for (auto i : members) {
      jobs[i].args[offset] = "-include-pch";
      jobs[i].args[offset + 1] = pch.output;
      jobs[i].inputs.insert(index);
    }
  }
  return count;
}

size_t prioritize(std::vector<Job> &jobs) {
  std::vector<std::pair<size_t, std::set<size_t>>> links;
  for (auto [i, job] : enumerate(jobs)) {
    for (auto input : job.inputs)
      jobs[input].users.push_back(i);
    if (job.kind != Job::Link)
      continue;
    auto &deps = links.emplace_back(i, std::set<size_t>()).second;
    auto visit = [&](auto &self, size_t index) -> void {
      if (deps.insert(index).second)
        for (auto input : jobs[index].inputs)
          self(self, input);
    };
    visit(visit, i);
  }
  // Start the biggest links early, while independent work can still overlap them.
  llvm::sort(links, [&](auto &a, auto &b) {
    if (a.second.size() != b.second.size())
      return a.second.size() > b.second.size();
    return jobs[a.first].output < jobs[b.first].output;
  });
  for (auto [rank, link] : enumerate(links))
    for (auto i : link.second)
      jobs[i].priority = std::min(jobs[i].priority, rank);
  return links.size();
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
  auto later = [&](size_t i, size_t j) {
    return std::tie(jobs[i].kind, jobs[i].priority, i) >
           std::tie(jobs[j].kind, jobs[j].priority, j);
  };
  std::priority_queue<size_t, std::vector<size_t>, decltype(later)> ready(later);
  for (auto [i, job] : enumerate(jobs))
    if (job.inputs.empty())
      ready.push(i);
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
  std::condition_variable changed;
  bool failed = false;
  size_t remaining = jobs.size();
  auto worker = [&] {
    std::unique_lock lock(mutex);
    while (true) {
      changed.wait(lock, [&] { return failed || !remaining || !ready.empty(); });
      if (failed || !remaining)
        return;
      size_t i = ready.top();
      ready.pop();
      auto &job = jobs[i];
      lock.unlock();
      bool success = run(job);
      lock.lock();
      if (!success) {
        errs() << "celta: build failed for " << job.output << '\n';
        failed = true;
      } else {
        if (job.kind == Job::Link)
          progress(job.output);
        --remaining;
        for (auto user : job.users) {
          jobs[user].inputs.erase(i);
          if (jobs[user].inputs.empty())
            ready.push(user);
        }
      }
      changed.notify_all();
    }
  };
  auto strategy = hardware_concurrency(workers);
  strategy.Limit = true;
  DefaultThreadPool pool(strategy);
  for (unsigned i = 0; i < pool.getMaxConcurrency(); ++i)
    pool.async(worker);
  pool.wait();
  if (failed)
    return 1;
  progress("all");
  return 0;
}
} // namespace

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
  size_t links = prioritize(jobs);
  outs() << objects << " compilations, " << headers << " precompiled headers, " << links
         << " links\n";
  outs().flush();
  return execute(jobs, workers, start, compile);
}
} // namespace celta
