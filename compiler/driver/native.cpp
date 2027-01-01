#include "jobs.h"
#include "snapshot.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Object/ArchiveWriter.h"
#include "llvm/Support/FileUtilities.h"
#include "llvm/Support/Format.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/Program.h"
#include "llvm/TargetParser/Host.h"
#include <atomic>
#include <chrono>
#include <fcntl.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace celta {
namespace {
using namespace llvm;
using namespace jobs;
namespace fs = sys::fs;
namespace path = sys::path;
using Clock = std::chrono::steady_clock;

bool error(const Twine &text) {
  errs() << "celta: " << text << '\n';
  return false;
}

bool safe(StringRef root, StringRef file) {
  if (!file.starts_with(root) || !file.drop_front(root.size()).starts_with("/") ||
      file.contains('\0') || file.contains("//") || file.ends_with("/"))
    return false;
  for (auto p = file; p != root; p = path::parent_path(p))
    if (p.empty() || path::filename(p) == ".." || path::filename(p) == "." ||
        fs::is_symlink_file(p))
      return false;
  return true;
}

std::string hashFile(StringRef file) {
  auto data = MemoryBuffer::getFile(file, false, false);
  return data ? digest((*data)->getBuffer()) : "";
}

int process(Args args, StringRef instances = "", int fd = -1, double *cpu = nullptr) {
  SmallVector<char *> argv, env;
  for (auto &arg : args)
    argv.push_back(arg.data());
  argv.push_back(nullptr);
  std::string added = ("CELTA_INSTANCES_OUTPUT=" + instances).str();
  for (auto p = environ; *p; ++p)
    if (!StringRef(*p).starts_with("CELTA_INSTANCES_OUTPUT="))
      env.push_back(*p);
  if (!instances.empty())
    env.push_back(added.data());
  env.push_back(nullptr);
  posix_spawn_file_actions_t actions;
  if (posix_spawn_file_actions_init(&actions))
    return 1;
  auto release = scope_exit([&] { posix_spawn_file_actions_destroy(&actions); });
  if (fd >= 0 && posix_spawn_file_actions_adddup2(&actions, fd, 3))
    return 1;
  pid_t pid;
  if (int rc = posix_spawnp(&pid, argv.front(), &actions, nullptr, argv.data(), env.data())) {
    error(args.front() + ": " + strerror(rc));
    return 1;
  }
  int status;
  rusage usage{};
  while (wait4(pid, &status, 0, &usage) < 0)
    if (errno != EINTR)
      return 1;
  if (cpu)
    *cpu = usage.ru_utime.tv_sec + usage.ru_stime.tv_sec +
           (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) * 1e-6;
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

bool archive(StringRef output, const Args &args) {
  std::vector<NewArchiveMember> members;
  for (auto &arg : args) {
    auto member = NewArchiveMember::getFile(arg, true);
    if (!member)
      return error(toString(member.takeError()));
    member->MemberName = path::filename(arg);
    members.push_back(std::move(*member));
  }
  auto kind = Triple(sys::getDefaultTargetTriple()).isOSDarwin() ? object::Archive::K_DARWIN
                                                                 : object::Archive::K_GNU;
  if (auto ec = writeArchive(output, members, SymtabWritingMode::NormalSymtab, kind, true, false))
    return error(toString(std::move(ec)));
  return true;
}

struct Build {
  TrackedCompile compile;
  std::string root, out, state, compiler, lib, stamp;
  tracking::Snapshot snapshot;
  std::vector<Job> jobs;
  Job config;
  StringSet<> owned;
  std::mutex report, fileLock;
  StringMap<std::string> content;

  // A file becomes immutable for the remainder of the run after its producer finishes.
  std::string inputHash(StringRef file) {
    {
      std::lock_guard lock(fileLock);
      if (auto it = content.find(file); it != content.end())
        return it->second;
    }
    auto hash = hashFile(file);
    std::lock_guard lock(fileLock);
    content[file] = hash;
    return hash;
  }
  Clock::time_point start = Clock::now();
  std::atomic<size_t> actions = 0, hits = 0;
  bool trace = std::getenv("CELTA_BUILD_TRACE");
  json::Array events;
  double configTime = 0, scriptTime = 0;

  double elapsed() const { return std::chrono::duration<double>(Clock::now() - start).count(); }

  bool claim(StringRef file) {
    if (!safe(out, file) ||
        (fs::exists(file) && (!owned.contains(file) || !fs::is_regular_file(file))))
      return error("unsafe or foreign output: " + file);
    owned.insert(file);
    return true;
  }

  bool ownership() {
    Args names;
    for (auto &entry : owned)
      names.push_back(entry.getKey().str());
    Writer w;
    w(names);
    return !replaceFile(state + "/owned", digest(w.data) + w.data);
  }

  bool load() {
    auto data = MemoryBuffer::getFile(state + "/owned");
    if (!data)
      return data.getError() == std::errc::no_such_file_or_directory;
    auto bytes = (*data)->getBuffer();
    Args names;
    Reader r{bytes.drop_front(std::min<size_t>(32, bytes.size()))};
    if (digest(r.data) != bytes.take_front(32) || !r(names) || !r.data.empty())
      return error("corrupt ownership record in " + state);
    for (auto &name : names)
      owned.insert(name);
    return true;
  }

  std::string record(const Job &job) { return state + "/" + digest(job.output); }

  std::string signature(const Job &job) {
    Writer key;
    key(stamp, job.kind, job.args, job.outputs, job.files);
    for (auto &file : job.files) {
      auto hash = inputHash(file);
      if (hash.empty())
        return {};
      key(hash);
    }
    if (job.kind == Object && job.args.front() != "cc")
      key(inputHash(job.args.front()));
    if (job.kind == Link || job.kind == Tool) {
      if (job.kind == Link) {
        if (auto linker = sys::findProgramByName("ld"))
          key(inputHash(*linker));
      }
      for (auto &arg : job.args) {
        if (is_contained(job.outputs, arg) || is_contained(job.files, arg))
          continue;
        if (!StringRef(arg).starts_with("-") && fs::is_regular_file(arg))
          key(inputHash(arg));
        if (StringRef(arg).starts_with("-l") || StringRef(arg).starts_with("@") ||
            StringRef(arg).starts_with("-Wl,-T"))
          return {};
      }
    }
    return digest(key.data);
  }

  const char *why(const Job &job) {
    if (job.kind == Test)
      return "test";
    auto data = MemoryBuffer::getFile(record(job));
    if (!data)
      return "new";
    StringRef bytes = (*data)->getBuffer();
    if (bytes.size() < 32 || digest(bytes.drop_front(32)) != bytes.take_front(32))
      return "damaged state";
    Reader r{bytes.drop_front(32)};
    std::string key, file;
    if (!r(key) || key.empty() || key != signature(job))
      return "inputs or command";
    for (auto &output : job.outputs) {
      if (!r(key) || key.empty() || hashFile(output) != key)
        return "output";
      std::lock_guard lock(fileLock);
      content[output] = key;
    }
    while (!r.data.empty())
      if (!r(file, key) || key.empty() || snapshot.get(file).key != key)
        return "header or lookup";
    return nullptr;
  }

  int run(const Job &job, double &cpu) {
    if (job.kind == Test)
      return process(job.args, "", -1, &cpu);
    Args args = job.args, temporaries;
    auto clean = scope_exit([&] {
      for (auto &name : temporaries)
        fs::remove(name);
    });
    for (auto &output : job.outputs) {
      if (!safe(out, output) || fs::create_directories(path::parent_path(output)))
        return 1;
      SmallString<256> file;
      if (fs::createUniqueFile(output + ".tmp-%%%%%%%%", file))
        return 1;
      auto &temp = temporaries.emplace_back(file.str());
      if (fs::remove(temp))
        return 1;
      for (auto &arg : args)
        if (arg == output)
          arg = temp;
    }
    int result = 0;
    auto observed = makeIntrusiveRefCnt<tracking::Inputs>(snapshot);
    if (job.kind == Object && args[0] != "cc") {
      auto depfile = temporaries.front() + ".d";
      FileRemover remove(depfile);
      args.insert(args.end(), {"-MD", "-MF", depfile, "-MT", "output"});
      result = process(args, "", -1, &cpu);
      if (!result) {
        auto dep = MemoryBuffer::getFile(depfile);
        if (!dep || !(*dep)->getBuffer().starts_with("output:"))
          return 1;
        auto body = (*dep)->getBuffer().drop_front(7);
        std::string file;
        while (!body.empty()) {
          char c = body.front();
          body = body.drop_front();
          if (c == '\\' && !body.empty()) {
            if (body.front() != '\n')
              file += body.front();
            body = body.drop_front();
          } else if (isSpace(c)) {
            if (!file.empty()) {
              if (!observed->status(file))
                observed->reusable = false;
              file.clear();
            }
          } else
            file += c;
        }
      }
    } else if (job.kind == Object && !is_contained(args, "-fcelta-index")) {
      result = compile(args, *observed);
    } else if (job.kind == Archive) {
      result = !archive(temporaries.front(), args);
    } else {
      if (job.kind == Object) {
        args.insert(args.begin(), compiler);
        observed->reusable = false;
      }
      result = process(args, job.kind == Link && temporaries.size() == 2 ? temporaries[1] : "", -1,
                       &cpu);
    }
    if (result)
      return result;
    Writer w;
    w(observed->reusable ? signature(job) : std::string());
    Args hashes;
    for (auto &file : temporaries) {
      if (!fs::is_regular_file(file) || fs::is_symlink_file(file)) {
        error("missing output of " + job.target + ": " + file);
        return 1;
      }
      hashes.push_back(hashFile(file));
      w(hashes.back());
    }
    observed->dependencies(w);
    for (auto [i, file] : enumerate(temporaries)) {
      auto &output = job.outputs[i];
      if (job.kind == Tool && hashFile(output) == hashes[i] &&
          fs::can_execute(output) == fs::can_execute(file))
        continue;
      if (auto ec = fs::rename(file, output)) {
        error(job.outputs[i] + ": " + ec.message());
        return 1;
      }
    }
    {
      std::lock_guard lock(fileLock);
      for (auto [i, hash] : enumerate(hashes))
        content[job.outputs[i]] = hash;
    }
    return bool(replaceFile(record(job), digest(w.data) + w.data));
  }

  bool configure(bool release, bool testing, StringRef target, StringRef triple) {
    auto source = root + "/build.c";
    if (!fs::is_regular_file(source))
      return error("expected build.c in " + root);
    config.kind = Object;
    config.output = state + "/build.o";
    config.outputs = {config.output};
    config.files = {source};
    config.args = {"cc", "-fcelta", "-std=c23", "-O0", "-o", config.output, "-c", source};
    Job link;
    link.kind = Link;
    link.output = state + "/configure";
    link.outputs = {link.output};
    link.files = {config.output, lib + "/libcelta_build.a", lib + "/libcelta_std.a"};
    link.args = {compiler, "cc", "-O0"};
    append_range(link.args, link.files);
    link.args.insert(link.args.end(), {"-o", link.output});
    if (!claim(config.output) || !claim(link.output) || !ownership())
      return false;
    double cpu = 0;
    for (auto job : {&config, &link})
      if (why(*job) && run(*job, cpu))
        return error("could not compile build.c");
    SmallString<256> path;
    int fd;
    if (fs::createUniqueFile(state + "/plan-%%%%%%%%", fd, path))
      return false;
    FileRemover remove(path);
    auto closeFile = scope_exit([&] { close(fd); });
    configTime = elapsed();
    if (process({link.output, release ? "1" : "0", testing ? "1" : "0", target.str(), triple.str(),
                 root, out, compiler, lib, "3"},
                "", fd))
      return error("build.c failed");
    scriptTime = elapsed() - configTime;
    auto plan = MemoryBuffer::getFile(path);
    if (!plan || (*plan)->getBufferSize() > 256 * 1024 * 1024)
      return false;
    return read((*plan)->getBuffer());
  }

  bool read(StringRef bytes) {
    Reader reader{bytes};
    uint32_t version, share, kind, selected, keep;
    std::string header;
    if (!reader(version, header, share) || version != CELTA_PLAN_VERSION || share > 1)
      return false;
    StringMap<size_t> producers;
    while (reader(kind) && kind) {
      auto &job = jobs.emplace_back();
      job.kind = kind - 1;
      if (job.kind > Group ||
          !reader(selected, keep, job.target, job.outputs, job.files, job.order, job.args) ||
          selected > 1 || keep > 1 || (job.kind != Test && job.outputs.empty()) ||
          (job.kind != Group && job.args.empty()) || (job.kind == Link && job.outputs.size() > 2))
        return false;
      for (auto *list : {&job.outputs, &job.files, &job.order, &job.args})
        if (any_of(*list, [](StringRef item) { return item.contains('\0'); }))
          return false;
      job.selected = selected;
      job.keep = keep;
      job.output = job.outputs.empty() ? job.target : job.outputs.front();
      for (auto &file : job.outputs) {
        if (!producers.try_emplace(file, jobs.size() - 1).second)
          return error("duplicate output: " + file);
        if (!safe(out, file) || StringRef(file).starts_with(state + "/") ||
            StringRef(file).starts_with(out + "/.celta-pch/") ||
            file == out + "/compile_commands.json" || file == out + "/products.json")
          return error("invalid output: " + file);
      }
    }
    if (!reader.ok || !reader.data.empty() || jobs.empty())
      return false;
    SmallVector<StringRef> thin;
    for (auto &job : jobs) {
      if (job.keep && job.kind == Archive)
        thin.push_back(job.output);
      for (auto *list : {&job.files, &job.order}) {
        for (auto &file : *list) {
          auto producer = producers.find(file);
          if (producer != producers.end())
            job.inputs.insert(producer->second);
          else if (list == &job.order || !fs::is_regular_file(file))
            return error("missing input: " + file);
        }
      }
      if (job.kind == Tool || (job.kind == Object && job.args.front() != "cc")) {
        auto executable = sys::findProgramByName(job.args.front());
        if (!executable)
          return error("missing tool: " + job.args.front());
        job.args.front() = *executable;
      }
    }
    for (auto &job : jobs)
      for (auto &output : job.outputs)
        for (auto dir = path::parent_path(output); dir != out && !dir.empty();
             dir = path::parent_path(dir))
          if (producers.contains(dir))
            return error("output is also a directory: " + dir);
    if (share && !shareNativeObjects(jobs, thin))
      return false;
    if (!header.empty())
      precompile(jobs, header, out);
    for (auto &job : jobs)
      for (auto &file : job.outputs)
        if (job.kind != Group && !claim(file))
          return false;
    return true;
  }

  bool publish() {
    json::Array database, products;
    auto row = [&](const Args &command, StringRef output) {
      json::Array args;
      if (command.front() == "cc")
        args.push_back(compiler);
      for (auto &arg : command)
        args.push_back(arg);
      database.push_back(json::Object{{"directory", root},
                                      {"arguments", std::move(args)},
                                      {"file", command.back()},
                                      {"output", output.str()}});
    };
    row(config.args, config.output);
    for (auto &job : jobs) {
      if (job.kind == Object && !StringRef(job.output).ends_with(".pch")) {
        // Editors need a command for each source in a unity build. Keep its preceding includes.
        auto &args = job.args;
        if (args.front() == "cc" && args.size() >= 4 && args[args.size() - 4] == "-o" &&
            args[args.size() - 2] == "-c") {
          size_t end = args.size() - 4;
          auto member = [&](size_t i) {
            return i + 1 < end && args[i] == "-include" && path::is_absolute(args[i + 1]) &&
                   StringRef(args[i + 1]).ends_with(".c");
          };
          for (size_t i = 0; i < end; ++i) {
            if (!member(i))
              continue;
            Args prefix(args.begin(), args.begin() + i);
            for (size_t j = i + 2; j < end; ++j)
              if (member(j))
                ++j;
              else
                prefix.push_back(args[j]);
            prefix.insert(prefix.end(), {"-fsyntax-only", args[i + 1]});
            row(prefix, job.output);
          }
        }
        row(args, job.output);
      } else if (job.kind != Object && job.kind != Group && job.kind != Test)
        products.push_back(json::Object{{"name", job.target},
                                        {"outputs", json::Array(job.outputs)},
                                        {"arguments", json::Array(job.args)},
                                        {"inputs", json::Array(job.files)}});
    }
    auto write = [&](StringRef name, json::Value value) {
      auto file = (out + "/" + name).str();
      if (!claim(file))
        return false;
      auto text = formatv("{0}", std::move(value)).str();
      return hashFile(file) == digest(text) || !replaceFile(file, text);
    };
    if (!claim(out + "/compile_commands.json") || !claim(out + "/products.json") || !ownership())
      return false;
    return write("compile_commands.json", std::move(database)) &&
           write("products.json",
                 json::Object{{"compiler", compiler}, {"targets", std::move(products)}});
  }
};
} // namespace

int nativeProject(StringRef sdk, unsigned workers, bool release, bool testing, StringRef target,
                  StringRef triple, TrackedCompile compile) {
  Build b{compile};
  SmallString<256> cwd;
  if (fs::current_path(cwd))
    return 1;
  b.root = cwd.str();
  b.out = b.root + (release ? "/out/celta-release" : "/out/celta-debug");
  b.state = b.out + "/.celta";
  auto prefix = path::parent_path(path::parent_path(programPath())).str();
  b.compiler = prefix + "/bin/celta";
  b.lib = prefix + "/" CELTA_LIB_DIR;
  if (!fs::is_regular_file(b.lib + "/libcelta_build.a"))
    b.lib = prefix;
  if (!safe(b.root, b.state) || fs::create_directories(b.state)) {
    error("unsafe or inaccessible build directory: " + b.state);
    return 1;
  }
  int fd = open(b.state.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0)
    return 1;
  auto closeDir = scope_exit([&] { close(fd); });
  if (flock(fd, LOCK_EX) || !b.load())
    return 1;
  Writer key;
  key(CELTA_PLAN_VERSION, b.root, sdk.str(), compilerStamp(), hashFile(programPath()),
      hashFile(b.compiler));
  for (auto name : {"SDKROOT", "MACOSX_DEPLOYMENT_TARGET", "PATH", "CPATH", "C_INCLUDE_PATH",
                    "LIBRARY_PATH", "SOURCE_DATE_EPOCH", "DEVELOPER_DIR", "CELTA_LLVM_ROOT"})
    key(std::string(getenv(name) ? getenv(name) : ""));
  b.stamp = digest(key.data);
  if (!b.configure(release, testing, target, triple) || !b.publish()) {
    error("could not load or publish the build plan");
    return 1;
  }
  double setup = b.elapsed();
  std::vector<const char *> reasons(b.jobs.size());
  std::vector<double> lookup(b.jobs.size());
  auto current = [&](size_t i) {
    if (b.trace)
      lookup[i] = b.elapsed();
    reasons[i] = b.why(b.jobs[i]);
    if (b.trace)
      lookup[i] = b.elapsed() - lookup[i];
    if (reasons[i])
      return 0;
    ++b.hits;
    if (b.trace) {
      std::lock_guard lock(b.report);
      b.events.push_back(json::Object{{"id", i},
                                      {"path", b.jobs[i].output},
                                      {"kind", b.jobs[i].kind},
                                      {"lookup", lookup[i]},
                                      {"reason", "cached"}});
    }
    return 1;
  };
  auto threadCPU = [] {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
  };
  auto run = [&](size_t i, unsigned worker) {
    auto &job = b.jobs[i];
    double start = b.elapsed(), cpu = 0;
    auto used = b.trace ? threadCPU() : 0;
    auto rc = b.run(job, cpu);
    if (b.trace)
      used = threadCPU() - used;
    ++b.actions;
    if (b.trace || rc || job.kind == Link || job.kind == Test) {
      std::lock_guard lock(b.report);
      if (rc)
        errs() << "celta: build failed for " << job.output << " (" << rc << ")\n";
      else if (job.kind == Link || job.kind == Test)
        outs() << format("%.3f s  ", b.elapsed()) << job.output << '\n';
      if (b.trace)
        b.events.push_back(
            json::Object{{"id", i},
                         {"path", job.output},
                         {"kind", job.kind},
                         {"worker", worker},
                         {"inputs", json::Array(job.inputs)},
                         {"start", start},
                         {"end", b.elapsed()},
                         {"cpu", used},
                         {"child_cpu", cpu},
                         {"priority", job.priority == SIZE_MAX ? -1 : int(job.priority)},
                         {"lookup", lookup[i]},
                         {"reason", reasons[i]}});
    }
    return rc;
  };
  int result = schedule(b.jobs, workers, current, run);
  if (b.trace) {
    json::Value trace =
        json::Object{{"setup", setup},          {"bootstrap", b.configTime},
                     {"build_c", b.scriptTime}, {"planning", setup - b.configTime - b.scriptTime},
                     {"elapsed", b.elapsed()},  {"events", std::move(b.events)}};
    if (replaceFile(b.state + "/trace.json", formatv("{0}", std::move(trace)).str()))
      return 1;
  }
  outs() << format("%.3f s  ", b.elapsed()) << b.actions.load() << " actions, " << b.hits.load()
         << " cached, " << format("%.3f s", setup) << " setup\n";
  return result;
}
} // namespace celta
