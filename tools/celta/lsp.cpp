#include "project.h"
#include "clang/Basic/IdentifierTable.h"
#include "clang/Lex/Lexer.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/LSP/Transport.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <poll.h>
#include <thread>
#include <unistd.h>

using namespace clang;
using celta::Symbol;
namespace lsp = llvm::lsp;
namespace json = llvm::json;
llvm::Expected<std::optional<std::string>> formatDocument(StringRef);

constexpr const char *projectMark = "CELTA_LSP_PROJECT";

namespace {
constexpr lsp::SymbolKind symbolKinds[] = {
    lsp::SymbolKind::Struct,     lsp::SymbolKind::Interface, lsp::SymbolKind::Method,
    lsp::SymbolKind::TypeParameter, lsp::SymbolKind::Function, lsp::SymbolKind::Variable,
    lsp::SymbolKind::Variable,   lsp::SymbolKind::Field,     lsp::SymbolKind::EnumMember,
    lsp::SymbolKind::Constant};
using CompletionKind = lsp::CompletionItemKind;
using Reply = lsp::Callback<json::Value>;

struct WorkspaceQuery {
  std::string query;
};
bool fromJSON(const json::Value &value, WorkspaceQuery &params, json::Path path) {
  return json::ObjectMapper(value, path).map("query", params.query);
}

struct RenameParams : lsp::TextDocumentPositionParams {
  std::string name;
};
bool fromJSON(const json::Value &value, RenameParams &params, json::Path path) {
  json::ObjectMapper map(value, path);
  return fromJSON(value, static_cast<lsp::TextDocumentPositionParams &>(params), path) && map &&
         map.map("newName", params.name);
}

struct HierarchyParams {
  json::Object item;
};
bool fromJSON(const json::Value &value, HierarchyParams &params, json::Path) {
  auto *object = value.getAsObject();
  auto *item = object ? object->getObject("item") : nullptr;
  if (item)
    params.item = *item;
  return item;
}

llvm::Error failure(const Twine &message, lsp::ErrorCode code = lsp::ErrorCode::RequestFailed) {
  return llvm::make_error<lsp::LSPError>(message.str(), code);
}

// The same file for every symbolic link to its folder. It does not have to exist.
std::string pathOf(const lsp::URIForFile &uri) {
  auto file = uri.file();
  SmallString<256> path;
  if (llvm::sys::fs::real_path(llvm::sys::path::parent_path(file), path))
    return file.str();
  llvm::sys::path::append(path, llvm::sys::path::filename(file));
  return path.str().str();
}

// How the editor calls each file that it has open.
std::map<std::string, std::string, std::less<>> opened;

// LLVM borrows the text of its own until the message is written.
std::string uriOf(StringRef path) {
  if (auto it = opened.find(path); it != opened.end())
    return it->second;
  auto uri = lsp::URIForFile::fromFile(path);
  if (uri)
    return uri->uri().str();
  llvm::consumeError(uri.takeError());
  return {};
}

json::Value location(StringRef path, lsp::Range range) {
  auto uri = uriOf(path);
  return uri.empty() ? json::Value(nullptr)
                     : json::Value(json::Object{{"uri", std::move(uri)}, {"range", range}});
}

// The bytes before a position.
size_t offsetOf(StringRef text, lsp::Position place) {
  size_t start = 0;
  for (int i = 0; i < place.line && start < text.size(); ++i)
    start = std::min(text.find('\n', start), text.size() - 1) + 1;
  auto line = text.drop_front(start).split('\n').first;
  size_t bytes = 0;
  for (int column = 0; bytes < line.size() && column < place.character;) {
    unsigned char c = line[bytes++];
    column += 1 + (c >= 0xf0);
    while (bytes < line.size() && (line[bytes] & 0xc0) == 0x80)
      ++bytes;
  }
  return start + bytes;
}

StringRef textIn(StringRef text, lsp::Range range) {
  return text.slice(offsetOf(text, range.start), offsetOf(text, range.end));
}

lsp::Range wholeRange(StringRef text) {
  auto last = text.rfind('\n');
  auto line = last == StringRef::npos ? text : text.drop_front(last + 1);
  return {{}, {int(text.count('\n')), celta::utf16Width(line)}};
}

// A text without what the formatter only moves, and where each character was.
struct Compact {
  std::string text;
  std::vector<size_t> places;
  explicit Compact(StringRef whole) {
    for (size_t i = 0; i < whole.size(); ++i) {
      if (isWhitespace(whole[i]))
        continue;
      places.push_back(i);
      // It writes the member access in another way.
      bool arrow = whole.substr(i, 2) == "->";
      text += arrow ? '.' : whole[i];
      i += arrow;
    }
  }
};

// The lines of the range as they are in the formatted text, or nothing if more than blanks change.
std::optional<TextEdit> formattedLines(StringRef text, StringRef output, lsp::Range range) {
  bool untouched = range.end.character == 0 && range.end.line > range.start.line;
  auto from = offsetOf(text, {range.start.line, 0});
  auto to = offsetOf(text, {range.end.line + !untouched, 0});
  Compact old(text), next(output);
  size_t first = llvm::lower_bound(old.places, from) - old.places.begin();
  size_t last = llvm::lower_bound(old.places, to) - old.places.begin();
  auto lines = StringRef(old.text).slice(first, last);
  if (lines.empty())
    return std::nullopt;
  // The same lines can be in more places.
  size_t found = StringRef::npos, start = 0;
  for (size_t i = old.text.find(lines); i <= first; i = old.text.find(lines, i + 1)) {
    found = next.text.find(lines, start);
    if (found == StringRef::npos)
      return std::nullopt;
    start = found + 1;
  }
  auto begin = next.places[found];
  auto end = output.find('\n', next.places[found + lines.size() - 1]);
  end = end == StringRef::npos ? output.size() : end + 1;
  auto line = output.take_front(begin).rfind('\n') + 1;
  if (!output.slice(line, begin).trim().empty() ||
      Compact(output.slice(begin, end)).text != lines)
    return std::nullopt;
  auto place = [&](size_t offset) { return wholeRange(text.take_front(offset)).end; };
  return TextEdit{{place(from), place(to)}, output.slice(line, end).str()};
}

struct Document {
  lsp::TextDocumentItem item;
  Analysis analysis;
  // It is of this text, although a file that it includes can have changed.
  bool analyzed = false;
  // It has to be analyzed again, and from the headers.
  bool dirty = true, restart = true;

  std::optional<Process> host;
  // The text that the host does not analyze again.
  std::string prefix;
  size_t capacity = 0;
  // Where the host has to stop if the last include is not reached.
  std::optional<uint32_t> fallback;
  llvm::sys::TimePoint<> started;
  Clock::time_point used;
  uint32_t job = 0;
};

// Something that the editor asked and has no answer yet.
struct Waiting {
  json::Value id;
  // The document that it needs, or empty for all of them.
  std::string path;
  // A change of the document leaves it without meaning.
  bool passing;
  Reply reply;
  llvm::unique_function<void(Reply)> run;
  // It also needs the index to have seen the disk.
  bool indexed = false;
};

struct Asked {
  json::Value id;
  std::string path;
  Reply reply;
  llvm::unique_function<void(Completion, Reply)> run;
};

struct Incoming {
  std::string text, method, path;
  json::Value id = nullptr;
  bool cancelled = false;
};

struct Server;
// Lets the server work while no message can be handled.
struct Input : lsp::JSONTransportInput {
  Server &server;
  explicit Input(Server &server) : server(server) {}
  bool hasError() const override { return false; }
  bool isEndOfInput() const override;
  llvm::LogicalResult readStandardMessage(std::string &message) override;
  llvm::LogicalResult readDelimitedMessage(std::string &message) override {
    return readStandardMessage(message);
  }
};

struct Server {
  Project project;
  ProjectIndex index;
  lsp::JSONTransport transport;
  lsp::MessageHandler handler{transport};
  std::map<std::string, Document> files;
  std::string current;
  bool shutdown = false;

  std::string raw;
  std::deque<Incoming> queue;
  bool ended = false;
  // The request that is being handled.
  Incoming active;
  std::vector<Waiting> waiting;
  std::map<uint32_t, Asked> asked;
  uint32_t jobs = 0;

  // The files that the documents include, as they are in the disk.
  std::map<std::string, std::pair<llvm::sys::TimePoint<>, uint64_t>> disk;
  Clock::time_point polled = Clock::now(), heard = polled, reported, retried = polled;
  bool showsProgress = false, progressing = false;
  size_t before = 0;

  // The one of the project, when it is not this one.
  std::string compiler;
  // It said that it does not know how the project compiles.
  bool warned = false;

  Server(StringRef include, StringRef directory)
      : project(include, directory), index(project),
        transport(std::make_unique<Input>(*this), llvm::outs()) {}

  // --- Messages ---

  void read() {
    char block[1 << 16];
    auto n = ::read(STDIN_FILENO, block, sizeof(block));
    if (n <= 0) {
      ended = n == 0 || (errno != EINTR && errno != EAGAIN);
      return;
    }
    raw.append(block, n);
    heard = Clock::now();
    size_t start = 0;
    while (true) {
      auto rest = StringRef(raw).drop_front(start);
      auto end = rest.find("\r\n\r\n");
      if (end == StringRef::npos)
        break;
      size_t size = 0;
      for (auto line : llvm::split(rest.take_front(end), "\r\n"))
        if (line.consume_front_insensitive("content-length:"))
          line.trim().getAsInteger(10, size);
      if (rest.size() - end - 4 < size)
        break;
      arrive(rest.substr(end + 4, size).str());
      start += end + 4 + size;
    }
    raw.erase(0, start);
  }

  void arrive(std::string text) {
    Incoming message;
    if (auto parsed = json::parse(text)) {
      if (auto *object = parsed->getAsObject()) {
        message.method = object->getString("method").value_or("").str();
        if (auto *id = object->get("id"))
          message.id = *id;
        auto *params = object->getObject("params");
        if (message.method == "$/cancelRequest" && params)
          if (auto *id = params->get("id"))
            return cancel(*id);
        if (auto *doc = params ? params->getObject("textDocument") : nullptr) {
          if (auto uri = lsp::URIForFile::fromURI(doc->getString("uri").value_or("")))
            message.path = pathOf(*uri);
          else
            llvm::consumeError(uri.takeError());
        }
      }
    } else {
      llvm::consumeError(parsed.takeError());
    }
    message.text = std::move(text);
    queue.push_back(std::move(message));
  }

  static void refuse(Reply &reply) {
    reply(failure("cancelled", lsp::ErrorCode::RequestCancelled));
  }
  void cancel(const json::Value &id) {
    for (auto &message : queue)
      if (message.id == id)
        message.cancelled = true;
    for (auto it = waiting.begin(); it != waiting.end(); ++it)
      if (it->id == id) {
        auto reply = std::move(it->reply);
        waiting.erase(it);
        return refuse(reply);
      }
    for (auto it = asked.begin(); it != asked.end(); ++it)
      if (it->second.id == id) {
        auto reply = std::move(it->second.reply);
        if (auto doc = files.find(it->second.path); doc != files.end() && doc->second.host)
          doc->second.host->channel.send(host::Cancel, it->first);
        asked.erase(it);
        return refuse(reply);
      }
  }

  // Everything asked before a change is about the text without it.
  bool deliverable(const Incoming &message) {
    if (message.method == "shutdown") {
      for (auto it = waiting.begin(); it != waiting.end();)
        if (it->indexed) {
          refuse(it->reply);
          it = waiting.erase(it);
        } else {
          ++it;
        }
      return waiting.empty() && asked.empty();
    }
    if (message.method != "textDocument/didChange" && message.method != "textDocument/didClose")
      return true;
    if (llvm::any_of(waiting,
                     [&](auto &w) {
                       return w.path.empty() || (w.path == message.path && !w.passing);
                     }) ||
        llvm::any_of(asked, [&](auto &a) { return a.second.path == message.path; }))
      return false;
    // The editor asks again after the change.
    auto gone = std::stable_partition(waiting.begin(), waiting.end(),
                                      [&](auto &w) { return w.path != message.path; });
    for (auto it = gone; it != waiting.end(); ++it)
      it->reply(failure("the document changed", lsp::ErrorCode::ContentModified));
    waiting.erase(gone, waiting.end());
    return true;
  }

  bool next(std::string &message) {
    while (true) {
      if (!queue.empty() && deliverable(queue.front())) {
        active = std::move(queue.front());
        queue.pop_front();
        message = std::move(active.text);
        return true;
      }
      if (ended && queue.empty())
        return false;
      schedule();
      bool more = index.step(Clock::now() + std::chrono::milliseconds(5));
      report();
      if (index.ready() && llvm::any_of(waiting, [](auto &w) { return w.indexed; }))
        wake();
      auto now = Clock::now();
      auto pause = now - heard < std::chrono::minutes(1) ? std::chrono::seconds(2)
                                                         : std::chrono::seconds(10);
      if (now - polled >= pause) {
        poll();
        more = true;
      }
      std::vector<Channel *> channels;
      for (auto &[path, doc] : files)
        if (doc.host)
          channels.push_back(&doc.host->channel);
      index.channels(channels);
      waitFor(channels, more ? 0 : index.ready() ? 2000 : 250, ended ? -1 : STDIN_FILENO);
      receive();
      index.receive();
      if (!ended && readable())
        read();
    }
  }
  static bool readable() {
    pollfd input{STDIN_FILENO, POLLIN, 0};
    return ::poll(&input, 1, 0) > 0;
  }

  // Runs it with the analysis of the document as it is now.
  void withDocument(const lsp::URIForFile &uri, Reply reply,
                    llvm::unique_function<void(Document *, Reply)> run, bool passing = false) {
    auto path = pathOf(uri);
    if (active.cancelled)
      return refuse(reply);
    auto it = files.find(path);
    if (it == files.end() || it->second.analyzed)
      return run(it == files.end() ? nullptr : &it->second, std::move(reply));
    waiting.push_back({active.id, path, passing, std::move(reply),
                       [this, path, run = std::move(run)](Reply reply) mutable {
                         run(&files[path], std::move(reply));
                       }});
  }
  // Runs it when every open document has its analysis.
  void withAll(Reply reply, llvm::unique_function<void(Reply)> run) {
    if (active.cancelled)
      return refuse(reply);
    if (llvm::all_of(files, [](auto &file) { return file.second.analyzed; }))
      return run(std::move(reply));
    waiting.push_back({active.id, {}, false, std::move(reply), std::move(run)});
  }
  void wake() {
    bool all = llvm::all_of(files, [](auto &file) { return file.second.analyzed; });
    auto ready = std::stable_partition(waiting.begin(), waiting.end(), [&](auto &w) {
      return w.path.empty() ? !all || (w.indexed && !index.ready()) : !files[w.path].analyzed;
    });
    std::vector<Waiting> run(std::move_iterator(ready), std::move_iterator(waiting.end()));
    waiting.erase(ready, waiting.end());
    for (auto &w : run) {
      resume(w.id);
      w.run(std::move(w.reply));
    }
  }
  // What goes on is that request, and not the last one that arrived.
  void resume(const json::Value &id) {
    active = {};
    active.id = id;
  }

  // --- Analysis ---

  std::vector<std::pair<const std::string, Document> *> byUse() {
    std::vector<std::pair<const std::string, Document> *> order;
    for (auto &file : files)
      order.push_back(&file);
    llvm::stable_sort(order, [&](auto *a, auto *b) {
      return std::pair(a->first == current, a->second.used) >
             std::pair(b->first == current, b->second.used);
    });
    return order;
  }

  // The host has the headers of this text.
  static bool serves(const Document &doc) {
    StringRef text = doc.item.text;
    return doc.host && !doc.restart && text.size() < doc.capacity &&
           host::pointOf(text) == doc.prefix.size() && text.starts_with(doc.prefix);
  }

  void schedule() {
    static const size_t limit = std::max(2u, std::thread::hardware_concurrency());
    constexpr size_t kept = 8;
    auto order = byUse();
    size_t running = llvm::count_if(order, [](auto *file) { return file->second.job != 0; });
    size_t hosts = 0;
    for (auto *file : order) {
      auto &[path, doc] = *file;
      if (doc.dirty && !doc.job && running < limit && ensure(path, doc)) {
        celta::Writer write;
        write(host::Request{doc.item.text, 0, {}});
        doc.job = ++jobs;
        doc.host->channel.send(host::Analyze, doc.job, write.data);
        ++running;
      }
      if (doc.host && ++hosts > kept && !doc.job &&
          llvm::none_of(asked, [&](auto &a) { return a.second.path == path; }))
        doc.host.reset();
    }
  }

  // Makes the host fit the document. False if the project does not compile it.
  bool ensure(const std::string &path, Document &doc) {
    if (serves(doc))
      return true;
    auto command = project.command(path, doc.item.languageId == "celta");
    if (!command) {
      doc.host.reset();
      doc.analyzed = true;
      doc.dirty = false;
      wake();
      return false;
    }
    StringRef text = doc.item.text;
    auto point = host::pointOf(text);
    if (point != doc.prefix.size() || !text.starts_with(doc.prefix))
      doc.fallback.reset();
    abandon(path);
    doc.host.reset();
    doc.prefix = text.take_front(point).str();
    doc.capacity = std::max<size_t>(1 << 16, 2 * text.size());
    doc.started = std::chrono::system_clock::now();
    doc.restart = false;
    auto process = Process::start([&](Channel &channel) {
      Texts texts;
      for (auto &[name, other] : files)
        texts[name] = other.item.text;
      host::run({project, *command, path, index.folder(), texts, doc.fallback.value_or(point),
                 doc.capacity},
                channel);
    });
    if (process)
      doc.host.emplace(std::move(*process));
    return doc.host.has_value();
  }

  // What was asked to a host that ends.
  void abandon(const std::string &path) {
    for (auto it = asked.begin(); it != asked.end();)
      if (it->second.path == path) {
        auto question = std::move(it->second);
        it = asked.erase(it);
        resume(question.id);
        question.run({}, std::move(question.reply));
      } else {
        ++it;
      }
  }

  void receive() {
    bool woken = false;
    for (auto &[path, doc] : files) {
      if (!doc.host)
        continue;
      std::deque<Message> messages;
      bool alive = doc.host->channel.receive(messages);
      for (auto &message : messages) {
        if (message.kind == host::Unreached) {
          uint32_t last = 0;
          celta::Reader read{message.data};
          read(last);
          if (doc.fallback == 0u && !doc.restart) {
            // Not even the first line is reached. Another try only helps with another command.
            abandon(path);
            doc.host.reset();
            doc.restart = true;
            doc.job = 0;
            accept(path, doc, read.data);
            woken = true;
            break;
          }
          // Nothing before it can be kept, so the next one starts there.
          doc.fallback = doc.fallback && *doc.fallback <= last ? 0 : last;
          doc.restart = true;
          doc.job = 0;
        } else if (message.job == doc.job) {
          doc.job = 0;
          accept(path, doc, message.data);
          woken = true;
        } else if (auto it = asked.find(message.job); it != asked.end()) {
          auto question = std::move(it->second);
          asked.erase(it);
          Completion found;
          celta::Reader{message.data}(found);
          resume(question.id);
          question.run(std::move(found), std::move(question.reply));
        }
      }
      if (alive || !doc.host || doc.restart)
        continue;
      // The headers make the compiler fail.
      abandon(path);
      doc.host.reset();
      doc.restart = true;
      if (std::exchange(doc.job, 0)) {
        accept(path, doc, {});
        woken = true;
      }
    }
    if (woken)
      wake();
  }

  void accept(const std::string &path, Document &doc, StringRef data) {
    doc.dirty = false;
    doc.analyzed = true;
    Analysis found;
    if (celta::Reader read{data}; !read(found)) {
      found = {};
      found.dependencies = std::move(doc.analysis.dependencies);
      found.problems.push_back({{}, lsp::DiagnosticSeverity::Error,
                                "the compiler failed with this text", {}, {}});
    }
    doc.analysis = std::move(found);
    publish(doc);
    celta::FileIndex index(doc.analysis.table);
    index.broken = llvm::any_of(doc.analysis.problems, [](auto &problem) {
      return problem.severity == lsp::DiagnosticSeverity::Error;
    });
    this->index.open(path, std::move(index));
    for (auto &file : doc.analysis.dependencies) {
      if (files.contains(file))
        continue;
      auto [it, fresh] = disk.try_emplace(file);
      if (fresh)
        it->second = stamp(file);
      // It can have changed after the compiler read it.
      if (it->second.first > doc.started && it->second.first < std::chrono::system_clock::now())
        doc.dirty = doc.restart = true;
    }
  }

  void publish(const Document &doc) {
    json::Array problems;
    for (auto &problem : doc.analysis.problems) {
      json::Object entry{{"range", problem.range},
                         {"severity", int(problem.severity)},
                         {"source", "celta"},
                         {"message", problem.message}};
      if (!problem.code.empty())
        entry["code"] = problem.code;
      json::Array notes;
      for (auto &note : problem.notes)
        if (auto place = location(note.file, note.range); place.getAsObject())
          notes.push_back(
              json::Object{{"location", std::move(place)}, {"message", note.message}});
      if (!notes.empty())
        entry["relatedInformation"] = std::move(notes);
      problems.push_back(std::move(entry));
    }
    transport.notify("textDocument/publishDiagnostics",
                     json::Object{{"uri", doc.item.uri.uri().str()},
                                  {"version", doc.item.version},
                                  {"diagnostics", std::move(problems)}});
  }

  // --- Changes ---

  static std::pair<llvm::sys::TimePoint<>, uint64_t> stamp(const std::string &path) {
    llvm::sys::fs::file_status status;
    if (llvm::sys::fs::status(path, status))
      return {};
    return {status.getLastModificationTime(), status.getSize()};
  }

  void poll() {
    auto last = std::exchange(polled, Clock::now());
    std::string error;
    bool changed = false;
    project.load(error, changed);
    if (changed) {
      if (auto now = project.otherCompiler(); now != compiler) {
        compiler = now;
        transport.notify("window/showMessage", json::Object{{"type", 2},
            {"message", "The project uses another version of Celta. Restart the server to use it."}});
      }
      index.sync();
      for (auto &[path, doc] : files)
        doc.dirty = doc.restart = true;
    }
    std::set<std::string> used;
    for (auto &[path, doc] : files)
      used.insert(doc.analysis.dependencies.begin(), doc.analysis.dependencies.end());
    for (auto it = disk.begin(); it != disk.end();) {
      auto &[path, known] = *it;
      if (!used.contains(path) || files.contains(path)) {
        it = disk.erase(it);
        continue;
      }
      if (auto now = stamp(path); now != known) {
        known = now;
        if (!sameContent(path, last))
          touch(path);
      }
      ++it;
    }
    // An include that was not found can be there now.
    if (polled - retried > std::chrono::seconds(10)) {
      retried = polled;
      for (auto &[path, doc] : files)
        if (doc.analysis.missing)
          doc.dirty = doc.restart = true;
    }
    index.poll();
  }

  bool sameContent(const std::string &path, Clock::time_point last) {
    auto it = index.all().find(celta::insideRoot(index.folder(), path));
    // The index can have seen the change before.
    if (it == index.all().end() || it->second.changed >= last)
      return false;
    auto text = llvm::MemoryBuffer::getFile(path, false, false);
    return text && index.current(it->second, (*text)->getBuffer());
  }

  // The documents that include it have to read it again.
  void touch(const std::string &changed) {
    for (auto &[path, doc] : files)
      if (path != changed && doc.analysis.dependencies.contains(changed)) {
        doc.dirty = doc.restart = true;
        stop(doc);
      }
  }
  static void stop(Document &doc) {
    if (doc.job && doc.host)
      doc.host->channel.send(host::Cancel, doc.job);
    doc.job = 0;
  }
  static bool inDisk(const std::string &path, StringRef content) {
    auto text = llvm::MemoryBuffer::getFile(path, false, false);
    return text && (*text)->getBuffer() == content;
  }

  void replace(const std::string &path, Document &doc) {
    current = path;
    doc.used = Clock::now();
    doc.dirty = true;
    doc.analyzed = false;
    stop(doc);
  }
  void open(const lsp::DidOpenTextDocumentParams &p) {
    auto path = pathOf(p.textDocument.uri);
    auto &doc = files[path];
    doc.item = p.textDocument;
    doc.restart = true;
    opened[path] = doc.item.uri.uri().str();
    replace(path, doc);
    if (!inDisk(path, doc.item.text))
      touch(path);
    if (!project.hasCommands() && !std::exchange(warned, true))
      transport.notify("window/showMessage", json::Object{{"type", 3},
          {"message", "Celta uses default options, because there is no compile_commands.json in " +
                          project.root + " nor in its build folders. Configure the project to use its own."}});
  }
  void change(const lsp::DidChangeTextDocumentParams &p) {
    auto it = files.find(pathOf(p.textDocument.uri));
    if (it == files.end() || p.textDocument.version <= it->second.item.version ||
        p.contentChanges.empty() || p.contentChanges.back().range)
      return;
    auto &doc = it->second;
    doc.item.version = p.textDocument.version;
    if (doc.item.text == p.contentChanges.back().text)
      return;
    doc.item.text = p.contentChanges.back().text;
    replace(it->first, doc);
    touch(it->first);
  }
  void close(const lsp::DidCloseTextDocumentParams &p) {
    auto path = pathOf(p.textDocument.uri);
    auto it = files.find(path);
    if (it == files.end())
      return;
    transport.notify("textDocument/publishDiagnostics",
                     lsp::PublishDiagnosticsParams(it->second.item.uri, it->second.item.version));
    abandon(path);
    bool saved = inDisk(path, it->second.item.text);
    files.erase(it);
    opened.erase(path);
    // From now on its changes come from the disk.
    disk[path] = stamp(path);
    index.close(path);
    if (!saved)
      touch(path);
  }

  void report() {
    auto [finished, total] = index.progress();
    finished -= before;
    total -= before;
    if (finished == total) {
      before += total;
      if (std::exchange(progressing, false))
        progress(json::Object{{"kind", "end"}});
      return;
    }
    auto now = Clock::now();
    // One or two files are ready before anybody can read it.
    if (!showsProgress || now - reported < std::chrono::milliseconds(200) ||
        (!progressing && total < 10))
      return;
    reported = now;
    if (!std::exchange(progressing, true)) {
      static auto create = handler.outgoingRequest<json::Value, lsp::NoParams>(
          "window/workDoneProgress/create",
          [](const json::Value &, llvm::Expected<lsp::NoParams> r) {
            if (!r)
              llvm::consumeError(r.takeError());
          });
      create(json::Object{{"token", "celta/index"}}, "celta/index");
      progress(json::Object{{"kind", "begin"}, {"title", "Indexing"}, {"percentage", 0}});
    }
    progress(json::Object{{"kind", "report"},
                          {"message", (Twine(finished) + "/" + Twine(total)).str()},
                          {"percentage", int(100 * finished / total)}});
  }
  void progress(json::Object value) {
    transport.notify("$/progress",
                     json::Object{{"token", "celta/index"}, {"value", std::move(value)}});
  }

  // --- Symbols ---

  struct Use {
    std::string path;
    lsp::Range range;
    uint8_t roles;
    uint64_t container;
    const celta::FileIndex::Name *name;
  };

  // Every use of the names that match, in the whole project.
  void each(llvm::function_ref<bool(const celta::FileIndex::Name &)> matches,
            llvm::function_ref<void(const Use &)> found) {
    auto visit = [&](const std::string &path, const celta::FileIndex &data) {
      std::vector<bool> wanted(data.names.size());
      bool any = false;
      for (size_t i = 0; i < data.names.size(); ++i)
        if (matches(data.names[i]))
          any = wanted[i] = true;
      if (any)
        for (auto &use : data.uses)
          if (wanted[use.name])
            found({path, use.range(), use.roles,
                   use.container == Symbol::none ? 0 : data.names[use.container].id,
                   &data.names[use.name]});
    };
    for (auto &[path, file] : index.all())
      visit(index.absolute(file), file.view());
    for (auto &[path, doc] : files)
      if (!celta::isProjectFile(index.folder(), path))
        visit(path, celta::FileIndex(doc.analysis.table));
  }
  void eachUse(const Document &doc, const Symbol &symbol,
               llvm::function_ref<void(const Use &)> found) {
    if (symbol.is(Symbol::Local) || !symbol.id) {
      for (auto &other : doc.analysis.table.symbols)
        if (other.id == symbol.id && other.targetFile == symbol.targetFile &&
            other.target == symbol.target)
          found({pathOf(doc.item.uri), other.use, other.roles, other.container, nullptr});
      return;
    }
    auto group = index.group(symbol.id);
    each([&](auto &name) { return group.contains(name.id); }, found);
  }

  static const Symbol *find(const Document *doc, lsp::Position place) {
    if (!doc)
      return nullptr;
    const Symbol *found = nullptr;
    for (auto &symbol : doc->analysis.table.symbols) {
      if (place < symbol.use.start)
        break;
      if (place < symbol.use.end && !symbol.is(Symbol::Expanded))
        found = &symbol;
    }
    return found;
  }
  // Runs it with the symbol at the position, and otherwise answers nothing.
  void withSymbol(const lsp::TextDocumentPositionParams &p, Reply reply,
                  llvm::unique_function<void(Document &, const Symbol &, Reply)> run,
                  bool all = false) {
    withDocument(p.textDocument.uri, std::move(reply),
                 [this, p, all, run = std::move(run)](Document *doc, Reply reply) mutable {
                   if (!find(doc, p.position))
                     return reply(json::Value(nullptr));
                   auto go = [this, p, run = std::move(run)](Reply reply) mutable {
                     auto it = files.find(pathOf(p.textDocument.uri));
                     auto *doc = it == files.end() ? nullptr : &it->second;
                     auto *symbol = find(doc, p.position);
                     if (!symbol)
                       return reply(json::Value(nullptr));
                     run(*doc, *symbol, std::move(reply));
                   };
                   all ? withAll(std::move(reply), std::move(go)) : go(std::move(reply));
                 });
  }
  static const std::string &targetOf(const Document &doc, const Symbol &symbol) {
    return doc.analysis.table.files[symbol.targetFile];
  }

  void definition(const lsp::TextDocumentPositionParams &p, Reply reply) {
    withSymbol(p, std::move(reply), [this](Document &doc, const Symbol &symbol, Reply reply) {
      auto &target = targetOf(doc, symbol);
      auto path = pathOf(doc.item.uri);
      std::vector<Use> found;
      // From the definition it goes to the declaration.
      bool here = symbol.is(Symbol::Definition);
      if (!symbol.is(Symbol::Local) && symbol.id)
        eachUse(doc, symbol, [&](const Use &use) {
          if ((use.roles & Symbol::Declaration) && bool(use.roles & Symbol::Definition) != here &&
              !(use.path == path && use.range == symbol.use))
            found.push_back(use);
        });
      bool direct = llvm::any_of(
          found, [&](auto &use) { return use.path == target && use.range == symbol.target; });
      if (found.empty() || direct)
        return reply(location(target, symbol.target));
      if (found.size() == 1)
        return reply(location(found[0].path, found[0].range));
      json::Array all;
      for (auto &use : found)
        all.push_back(location(use.path, use.range));
      reply(json::Value(std::move(all)));
    });
  }
  void typeDefinition(const lsp::TextDocumentPositionParams &p, Reply reply) {
    withSymbol(p, std::move(reply), [](Document &doc, const Symbol &symbol, Reply reply) {
      if (symbol.typeFile != Symbol::none)
        return reply(location(doc.analysis.table.files[symbol.typeFile], symbol.type));
      reply(symbol.kind == Symbol::TypeName ? location(targetOf(doc, symbol), symbol.target)
                                            : json::Value(nullptr));
    });
  }
  void hover(const lsp::TextDocumentPositionParams &p, Reply reply) {
    withSymbol(p, std::move(reply), [](Document &doc, const Symbol &symbol, Reply reply) {
      lsp::Hover hover(symbol.use);
      hover.contents = {lsp::MarkupKind::Markdown, doc.analysis.table.hovers[symbol.hover]};
      reply(json::Value(hover));
    });
  }
  void highlight(const lsp::TextDocumentPositionParams &p, Reply reply) {
    withSymbol(p, std::move(reply), [](Document &doc, const Symbol &symbol, Reply reply) {
      json::Array result;
      for (auto &other : doc.analysis.table.symbols)
        if (other.id == symbol.id && (other.id || other.target == symbol.target))
          result.push_back(json::Object{{"range", other.use}, {"kind", 1}});
      reply(json::Value(std::move(result)));
    });
  }
  void references(const lsp::ReferenceParams &p, Reply reply) {
    bool declarations = p.context.includeDeclaration;
    withSymbol(
        p, std::move(reply),
        [this, declarations](Document &doc, const Symbol &symbol, Reply reply) {
          json::Array result;
          auto &target = targetOf(doc, symbol);
          bool listed = false;
          eachUse(doc, symbol, [&](const Use &use) {
            listed |= use.path == target && use.range == symbol.target;
            if (declarations || !(use.roles & Symbol::Declaration))
              result.push_back(location(use.path, use.range));
          });
          // The project uses what others declare.
          if (declarations && !listed)
            result.insert(result.begin(), location(target, symbol.target));
          reply(json::Value(std::move(result)));
        },
        true);
  }
  void implementation(const lsp::TextDocumentPositionParams &p, Reply reply) {
    withSymbol(
        p, std::move(reply),
        [this](Document &, const Symbol &symbol, Reply reply) {
          json::Array result;
          each([&](auto &name) { return name.id == symbol.id || name.owner == symbol.id; },
               [&](const Use &use) {
                 if ((use.roles & Symbol::Implementation) ||
                     (use.name->owner == symbol.id && (use.roles & Symbol::Definition)))
                   result.push_back(location(use.path, use.range));
               });
          reply(json::Value(std::move(result)));
        },
        true);
  }

  void workspace(const WorkspaceQuery &p, Reply reply) {
    withAll(std::move(reply), [this, query = p.query](Reply reply) {
      struct Entry {
        bool prefix;
        std::string label;
        Use use;
      };
      std::vector<Entry> entries;
      std::unordered_set<uint64_t> defined;
      auto label = [](const celta::FileIndex::Name &name, bool impl) {
        return (impl ? "impl " : "") + name.text;
      };
      each(
          [&](auto &name) {
            return (name.kind != Symbol::Property && name.kind != Symbol::EnumMember) ||
                           !query.empty()
                       ? StringRef("impl " + name.text).contains_insensitive(query)
                       : false;
          },
          [&](const Use &use) {
            bool impl = use.roles & Symbol::Implementation;
            if (!impl && !(use.roles & Symbol::Declaration))
              return;
            auto text = label(*use.name, impl);
            if (!StringRef(text).contains_insensitive(query))
              return;
            if (use.roles & Symbol::Definition)
              defined.insert(use.name->id);
            entries.push_back({StringRef(text).starts_with_insensitive(query), text, use});
          });
      llvm::erase_if(entries, [&](auto &entry) {
        return !(entry.use.roles & (Symbol::Definition | Symbol::Implementation)) &&
               defined.contains(entry.use.name->id);
      });
      llvm::stable_sort(entries, [](auto &a, auto &b) {
        return std::tuple(!a.prefix, a.label.size()) < std::tuple(!b.prefix, b.label.size());
      });
      json::Array result;
      for (auto &entry : ArrayRef(entries).take_front(500))
        result.push_back(json::Object{{"name", entry.label},
                                      {"kind", int(symbolKinds[entry.use.name->kind])},
                                      {"containerName", entry.use.name->scope},
                                      {"location", location(entry.use.path, entry.use.range)}});
      reply(json::Value(std::move(result)));
    });
  }

  // --- Rename ---

  static bool renames(const Symbol &symbol) {
    return symbol.id && symbol.kind != Symbol::Macro && symbol.name != "Self" &&
           (symbol.is(Symbol::Local) || symbol.is(Symbol::Inside));
  }
  void prepareRename(const lsp::TextDocumentPositionParams &p, Reply reply) {
    withSymbol(p, std::move(reply), [](Document &, const Symbol &symbol, Reply reply) {
      if (!renames(symbol))
        return reply(failure("only what the project declares can have another name"));
      reply(json::Value(json::Object{{"range", symbol.use}, {"placeholder", symbol.name}}));
    });
  }
  static bool isName(StringRef text) {
    static LangOptions options = [] {
      LangOptions options;
      options.C99 = options.C11 = options.C17 = options.C23 = options.Bool = true;
      return options;
    }();
    static IdentifierTable known(options);
    return isValidAsciiIdentifier(text) &&
           known.get(text).getTokenID() == tok::identifier &&
           !llvm::is_contained({"namespace", "interface", "impl", "generic", "defer", "Self"},
                               text);
  }
  // Warns about the places that have the name and the index cannot tell.
  void warn(StringRef name) {
    static const LangOptions options;
    std::string first;
    size_t count = 0;
    auto look = [&](const std::string &path, const celta::FileIndex *data) {
      std::string text;
      if (auto open = files.find(path); open != files.end())
        text = open->second.item.text;
      else if (auto file = llvm::MemoryBuffer::getFile(path, false, false))
        text = (*file)->getBuffer().str();
      if (!StringRef(text).contains(name))
        return;
      std::set<std::pair<int, int>> known;
      if (data)
        for (auto &use : data->uses)
          known.insert({use.line, use.column});
      Lexer lexer(SourceLocation(), options, text.data(), text.data(), text.data() + text.size());
      Token token;
      for (lexer.LexFromRawLexer(token); token.isNot(tok::eof); lexer.LexFromRawLexer(token)) {
        if (token.isNot(tok::raw_identifier) || token.getRawIdentifier() != name)
          continue;
        auto offset = token.getRawIdentifier().data() - text.data();
        auto place = wholeRange(StringRef(text).take_front(offset)).end;
        if (known.contains({place.line, place.character}) || count++)
          continue;
        first = path + ":" + std::to_string(place.line + 1);
      }
    };
    for (auto &[path, file] : index.all())
      if (file.view().broken)
        look(index.absolute(file), &file.view());
    for (auto &path : project.others)
      if (celta::isProjectFile(index.folder(), path))
        look(path, nullptr);
    if (!count)
      return;
    auto more = count > 1 ? " and " + std::to_string(count - 1) + " more places" : std::string();
    transport.notify("window/showMessage",
                     json::Object{{"type", 2},
                                  {"message", first + more + " also have '" + name.str() +
                                                  "', but the file has errors or is not Celta. "
                                                  "Check if they need the new name."}});
  }

  void rename(const RenameParams &p, Reply reply) {
    withSymbol(
        p, std::move(reply),
        [this, p](Document &doc, const Symbol &symbol, Reply reply) {
          auto &name = p.name;
          if (!renames(symbol))
            return reply(failure("only what the project declares can have another name"));
          if (!isName(name))
            return reply(failure("'" + name + "' is not a valid name"));
          if (!symbol.is(Symbol::Local) && !index.ready())
            return reply(failure("the project is still being indexed"));
          if (symbol.is(Symbol::Local))
            return renameAll(doc, symbol, name, std::move(reply));
          // Another program can have changed files a moment ago.
          index.poll();
          auto go = [this, p](Reply reply) {
            auto it = files.find(pathOf(p.textDocument.uri));
            auto *doc = it == files.end() ? nullptr : &it->second;
            auto *symbol = find(doc, p.position);
            symbol ? renameAll(*doc, *symbol, p.name, std::move(reply)) : reply(json::Value(nullptr));
          };
          waiting.push_back({active.id, {}, false, std::move(reply), std::move(go), true});
        },
        true);
  }
  void renameAll(const Document &doc, const Symbol &symbol, const std::string &name, Reply reply) {
    std::map<std::string, std::vector<TextEdit>> edits;
    std::string problem;
    auto add = [&](const Use &use) {
      if (use.roles & Symbol::Expanded) {
        if (problem.empty())
          problem = "a macro that " + use.path + ":" +
                    std::to_string(use.range.start.line + 1) + " uses has '" + symbol.name +
                    "' in its body";
        return;
      }
      edits[use.path].push_back({use.range, name});
    };
    // An interface and those that implement it name the operation together.
    auto group = index.group(symbol.owner ? symbol.owner : symbol.id);
    if (symbol.is(Symbol::Local))
      eachUse(doc, symbol, add);
    else
      each([&](auto &other) { return group.contains(other.id) || group.contains(other.owner); },
           add);
    json::Array changes;
    for (auto &[path, list] : edits) {
      auto open = files.find(path);
      std::unique_ptr<llvm::MemoryBuffer> buffer;
      StringRef text;
      if (open != files.end()) {
        text = open->second.item.text;
      } else if (auto file = llvm::MemoryBuffer::getFile(path, false, false)) {
        buffer = std::move(*file);
        text = buffer->getBuffer();
      }
      llvm::sort(list, [](auto &a, auto &b) { return a.range.start < b.range.start; });
      json::Array items;
      for (auto &edit : list) {
        if (textIn(text, edit.range) != symbol.name && problem.empty())
          problem = path + " changed, try again";
        items.push_back(lsp::TextEdit{edit.range, edit.text});
      }
      json::Object id{{"uri", uriOf(path)}, {"version", nullptr}};
      if (open != files.end())
        id["version"] = open->second.item.version;
      changes.push_back(
          json::Object{{"textDocument", std::move(id)}, {"edits", std::move(items)}});
    }
    if (!problem.empty())
      return reply(failure(problem));
    if (!symbol.is(Symbol::Local))
      warn(symbol.name);
    reply(json::Value(json::Object{{"documentChanges", std::move(changes)}}));
  }

  // --- Calls ---

  static json::Object callItem(const Use &use) {
    json::Object item{{"name", use.name->text},
                      {"uri", uriOf(use.path)},
                      {"kind", int(symbolKinds[use.name->kind])},
                      {"range", use.range},
                      {"selectionRange", use.range},
                      {"data", std::to_string(use.name->id)}};
    if (!use.name->scope.empty())
      item["detail"] = use.name->scope;
    return item;
  }
  // Where to go for each one: its body, or else its first declaration.
  std::map<uint64_t, Use> places(const std::set<uint64_t> &ids) {
    std::map<uint64_t, Use> found;
    each([&](auto &name) { return ids.contains(name.id); },
         [&](const Use &use) {
           if (!(use.roles & Symbol::Declaration))
             return;
           auto [it, fresh] = found.try_emplace(use.name->id, use);
           if (!fresh && (use.roles & Symbol::Definition) && !(it->second.roles & Symbol::Definition))
             it->second = use;
         });
    return found;
  }
  static uint64_t itemId(const HierarchyParams &p) {
    uint64_t id = 0;
    p.item.getString("data").value_or("").getAsInteger(10, id);
    return id;
  }
  void prepareCalls(const lsp::TextDocumentPositionParams &p, Reply reply) {
    withSymbol(p, std::move(reply), [this](Document &, const Symbol &symbol, Reply reply) {
      if (symbol.kind != Symbol::Function && symbol.kind != Symbol::Method)
        return reply(json::Value(nullptr));
      json::Array result;
      for (auto &[id, use] : places({symbol.id}))
        result.push_back(callItem(use));
      reply(json::Value(std::move(result)));
    });
  }
  void incoming(const HierarchyParams &p, Reply reply) {
    withAll(std::move(reply), [this, id = itemId(p)](Reply reply) {
      std::map<std::pair<uint64_t, std::string>, std::vector<lsp::Range>> calls;
      std::set<uint64_t> callers;
      each([&](auto &name) { return name.id == id; },
           [&](const Use &use) {
             if (!(use.roles & Symbol::Call) || !use.container)
               return;
             callers.insert(use.container);
             calls[{use.container, use.path}].push_back(use.range);
           });
      json::Array result;
      auto found = places(callers);
      for (auto &[caller, ranges] : calls)
        if (auto it = found.find(caller.first); it != found.end())
          result.push_back(json::Object{{"from", callItem(it->second)},
                                        {"fromRanges", json::Array(ranges)}});
      reply(json::Value(std::move(result)));
    });
  }
  void outgoing(const HierarchyParams &p, Reply reply) {
    withAll(std::move(reply), [this, id = itemId(p)](Reply reply) {
      std::map<uint64_t, std::vector<lsp::Range>> calls;
      std::set<uint64_t> callees;
      for (auto &[path, file] : index.all()) {
        auto &data = file.view();
        for (auto &use : data.uses)
          if ((use.roles & Symbol::Call) && use.container != Symbol::none &&
              data.names[use.container].id == id) {
            callees.insert(data.names[use.name].id);
            calls[data.names[use.name].id].push_back(use.range());
          }
      }
      json::Array result;
      for (auto &[callee, use] : places(callees))
        result.push_back(json::Object{{"to", callItem(use)},
                                      {"fromRanges", json::Array(calls[callee])}});
      reply(json::Value(std::move(result)));
    });
  }

  // --- One document ---

  void codeAction(const lsp::CodeActionParams &p, Reply reply) {
    withDocument(p.textDocument.uri, std::move(reply), [p](Document *doc, Reply reply) {
      json::Array result;
      if (doc && (p.context.only.empty() || llvm::is_contained(p.context.only, "quickfix")))
        for (auto &fix : doc->analysis.fixes) {
          if (p.range.end < fix.block.start || fix.block.end <= p.range.start)
            continue;
          json::Array edits;
          for (auto &edit : fix.edits)
            edits.push_back(lsp::TextEdit{edit.range, edit.text});
          json::Object id{{"uri", doc->item.uri.uri().str()}, {"version", doc->item.version}};
          json::Object change{{"textDocument", std::move(id)}, {"edits", std::move(edits)}};
          json::Object edit{{"documentChanges", json::Array{std::move(change)}}};
          result.push_back(json::Object{
              {"title", fix.title}, {"kind", "quickfix"}, {"edit", std::move(edit)}});
        }
      reply(json::Value(std::move(result)));
    });
  }

  // Asks the host what fits in a place of the text as it is now.
  void ask(const lsp::URIForFile &uri, size_t offset, StringRef prefix, Reply reply,
           llvm::unique_function<void(Completion, Reply)> run) {
    if (active.cancelled)
      return refuse(reply);
    auto path = pathOf(uri);
    auto &doc = files[path];
    doc.used = Clock::now();
    if (!ensure(path, doc))
      return run({}, std::move(reply));
    // A place inside the includes needs the compiler from the start.
    if (offset < doc.fallback.value_or(doc.prefix.size()))
      return run({}, std::move(reply));
    celta::Writer write;
    write(host::Request{doc.item.text, uint32_t(offset), prefix.str()});
    auto job = ++jobs;
    asked.try_emplace(job, Asked{active.id, path, std::move(reply), std::move(run)});
    doc.host->channel.send(host::Complete, job, write.data);
  }

  void signature(const lsp::TextDocumentPositionParams &p, Reply reply) {
    auto it = files.find(pathOf(p.textDocument.uri));
    if (it == files.end())
      return reply(json::Value(nullptr));
    ask(p.textDocument.uri, offsetOf(it->second.item.text, p.position), {}, std::move(reply),
        [](Completion found, Reply reply) {
          if (found.signatures.empty())
            return reply(json::Value(nullptr));
          json::Array signatures;
          for (size_t i = 0; i < found.signatures.size(); ++i) {
            json::Array parameters;
            for (auto &range : found.parameters[i])
              parameters.push_back(json::Object{
                  {"label", json::Array{range.start.character, range.end.character}}});
            signatures.push_back(json::Object{{"label", found.signatures[i]},
                                              {"parameters", std::move(parameters)}});
          }
          reply(json::Value(json::Object{{"signatures", std::move(signatures)},
                                         {"activeSignature", 0},
                                         {"activeParameter", found.active}}));
        });
  }

  void complete(const lsp::TextDocumentPositionParams &p, Reply reply) {
    auto it = files.find(pathOf(p.textDocument.uri));
    if (it == files.end())
      return reply(json::Value(json::Array()));
    auto offset = offsetOf(it->second.item.text, p.position);
    auto before = StringRef(it->second.item.text).take_front(offset).rsplit('\n');
    auto line = before.second.empty() && !StringRef(it->second.item.text).take_front(offset).contains('\n')
                    ? before.first
                    : before.second;
    constexpr StringRef ident = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
    auto prefix = line.drop_front(line.find_last_not_of(ident) + 1).str();
    auto context = line.drop_back(prefix.size()).rtrim();
    bool space = context.consume_back("::");
    bool member = !space && (context.consume_back(".") || context.consume_back("->"));
    context = context.rtrim();
    // Type<args>:: offers the same functions for every instance.
    if (space && context.ends_with(">")) {
      int angles = 0;
      do {
        angles += context.back() == '>' ? 1 : context.back() == '<' ? -1 : 0;
        context = context.drop_back();
      } while (angles && !context.empty());
      context = context.rtrim();
    }
    auto name = context.drop_front(context.find_last_not_of(ident) + 1).str();
    auto emit = [](json::Array &result, StringRef prefix, const std::vector<Item> &items) {
      for (auto &item : items)
        if (StringRef(item.name).starts_with_insensitive(prefix)) {
          lsp::CompletionItem entry(item.name, item.kind);
          entry.detail = item.detail;
          result.push_back(entry);
        }
    };
    if (space) {
      std::string path = name;
      context = context.drop_back(name.size()).rtrim();
      while (context.consume_back("::")) {
        context = context.rtrim();
        auto outer = context.drop_front(context.find_last_not_of(ident) + 1);
        path = (outer + "::" + path).str();
        context = context.drop_back(outer.size()).rtrim();
      }
      return withDocument(p.textDocument.uri, std::move(reply), [=](Document *doc, Reply reply) {
        json::Array result;
        if (doc)
          for (auto *scopes : {&doc->analysis.spaces, &doc->analysis.types}) {
            auto it = llvm::find_if(*scopes, [&](auto &scope) { return scope.name == path; });
            // Inside a namespace the path can start at any of the enclosing ones.
            if (it == scopes->end())
              it = llvm::find_if(*scopes, [&](auto &scope) {
                return StringRef(scope.name).ends_with("::" + path);
              });
            if (it != scopes->end())
              emit(result, prefix, it->items);
          }
        reply(json::Value(std::move(result)));
      });
    }
    ask(p.textDocument.uri, offset - prefix.size(), prefix, std::move(reply),
        [=, this](Completion found, Reply reply) {
          json::Array result;
          emit(result, prefix, found.items);
          if (member && !result.empty())
            return reply(json::Value(std::move(result)));
          // What is being written can hide it from the compiler.
          withDocument(p.textDocument.uri, std::move(reply),
                       [=, result = std::move(result)](Document *doc, Reply reply) mutable {
                         if (doc && member) {
                           const Listing *last = nullptr;
                           for (auto &scope : doc->analysis.variables)
                             if (scope.name == name && scope.place < p.position &&
                                 (!last || last->place < scope.place))
                               last = &scope;
                           if (last)
                             emit(result, prefix, last->items);
                         } else if (doc) {
                           for (auto &scope : doc->analysis.spaces)
                             if (StringRef(scope.name).starts_with_insensitive(prefix) &&
                                 !StringRef(scope.name).contains("::"))
                               result.push_back(
                                   lsp::CompletionItem(scope.name, CompletionKind::Module));
                           for (StringRef word : {"namespace", "interface", "impl", "for",
                                                  "generic", "defer", "Self"})
                             if (word.starts_with_insensitive(prefix))
                               result.push_back(lsp::CompletionItem(word, CompletionKind::Keyword));
                         }
                         reply(json::Value(std::move(result)));
                       });
        });
  }

  void symbols(const lsp::DocumentSymbolParams &p, Reply reply) {
    withDocument(
        p.textDocument.uri, std::move(reply),
        [](Document *doc, Reply reply) {
          json::Array result;
          if (doc)
            for (auto &s : doc->analysis.table.symbols)
              if (s.inOutline()) {
                lsp::DocumentSymbol entry(s.label(), symbolKinds[s.kind], s.use, s.use);
                entry.detail = s.detail;
                result.push_back(entry);
              }
          reply(json::Value(std::move(result)));
        },
        true);
  }
  void tokens(const lsp::DocumentSymbolParams &p, Reply reply) {
    withDocument(
        p.textDocument.uri, std::move(reply),
        [](Document *doc, Reply reply) {
          json::Array data;
          lsp::Position last;
          if (doc)
            for (auto &s : doc->analysis.table.symbols) {
              if (s.is(Symbol::Expanded))
                continue;
              auto start = s.use.start;
              data.push_back(start.line - last.line);
              data.push_back(start.character - (start.line == last.line ? last.character : 0));
              data.push_back(s.use.end.character - start.character);
              data.push_back(int(s.kind));
              data.push_back(s.is(Symbol::Declaration) ? 1 : s.is(Symbol::Implementation) ? 2 : 0);
              last = start;
            }
          reply(json::Value(json::Object{{"data", std::move(data)}}));
        },
        true);
  }
  void hints(const lsp::InlayHintsParams &p, Reply reply) {
    withDocument(
        p.textDocument.uri, std::move(reply),
        [range = p.range](Document *doc, Reply reply) {
          json::Array result;
          if (doc)
            for (auto &hint : doc->analysis.hints)
              if (range.start <= hint.place && hint.place <= range.end) {
                lsp::InlayHint entry(hint.kind, hint.place);
                entry.label = hint.text;
                entry.paddingRight = hint.kind == lsp::InlayHintKind::Parameter;
                result.push_back(entry);
              }
          reply(json::Value(std::move(result)));
        },
        true);
  }

  void format(const lsp::DocumentSymbolParams &p, Reply reply) {
    formatLines(p.textDocument.uri, std::nullopt, std::move(reply));
  }
  void formatRange(const lsp::InlayHintsParams &p, Reply reply) {
    formatLines(p.textDocument.uri, p.range, std::move(reply));
  }
  void formatLines(const lsp::URIForFile &uri, std::optional<lsp::Range> range, Reply reply) {
    auto it = files.find(pathOf(uri));
    json::Array edits;
    if (it != files.end()) {
      StringRef code = it->second.item.text;
      auto output = formatDocument(code);
      if (!output)
        return reply(output.takeError());
      if (*output && code != **output) {
        TextEdit edit{wholeRange(code), **output};
        if (range) {
          auto lines = formattedLines(code, **output, *range);
          if (!lines)
            return reply(failure("these lines can only be formatted with the whole file"));
          edit = std::move(*lines);
        }
        if (textIn(code, edit.range) != edit.text)
          edits.push_back(lsp::TextEdit{edit.range, std::move(edit.text)});
      }
    }
    reply(json::Value(std::move(edits)));
  }

  // --- Session ---

  void init(const lsp::InitializeParams &p, Reply reply) {
    showsProgress = p.capabilities.workDoneProgress;
    json::Object legend{
        {"tokenTypes", json::Array{"type", "interface", "method", "typeParameter", "function",
                                   "parameter", "variable", "property", "enumMember", "macro"}},
        {"tokenModifiers", json::Array{"declaration", "definition"}}};
    json::Object capabilities{
        {"textDocumentSync", 1},
        {"definitionProvider", true},
        {"typeDefinitionProvider", true},
        {"completionProvider",
         json::Object{{"triggerCharacters", json::Array{":", ".", ">"}}}},
        {"signatureHelpProvider", json::Object{{"triggerCharacters", json::Array{"(", ","}}}},
        {"referencesProvider", true},
        {"documentHighlightProvider", true},
        {"implementationProvider", true},
        {"documentSymbolProvider", true},
        {"workspaceSymbolProvider", true},
        {"renameProvider", json::Object{{"prepareProvider", true}}},
        {"callHierarchyProvider", true},
        {"inlayHintProvider", true},
        {"semanticTokensProvider", json::Object{{"legend", std::move(legend)}, {"full", true}}},
        {"hoverProvider", true},
        {"codeActionProvider", json::Object{{"codeActionKinds", json::Array{"quickfix"}}}},
        {"documentFormattingProvider", true},
        {"documentRangeFormattingProvider", true}};
    reply(json::Value(json::Object{{"capabilities", std::move(capabilities)}}));
  }
  void stop(const lsp::NoParams &, Reply reply) {
    shutdown = true;
    reply(json::Value(nullptr));
  }

  int run() {
    handler.method("initialize", this, &Server::init);
    handler.method("shutdown", this, &Server::stop);
    handler.notification("textDocument/didOpen", this, &Server::open);
    handler.notification("textDocument/didChange", this, &Server::change);
    handler.notification("textDocument/didClose", this, &Server::close);
    handler.method("textDocument/definition", this, &Server::definition);
    handler.method("textDocument/typeDefinition", this, &Server::typeDefinition);
    handler.method("textDocument/completion", this, &Server::complete);
    handler.method("textDocument/signatureHelp", this, &Server::signature);
    handler.method("textDocument/references", this, &Server::references);
    handler.method("textDocument/documentHighlight", this, &Server::highlight);
    handler.method("textDocument/implementation", this, &Server::implementation);
    handler.method("workspace/symbol", this, &Server::workspace);
    handler.method("textDocument/documentSymbol", this, &Server::symbols);
    handler.method("textDocument/prepareRename", this, &Server::prepareRename);
    handler.method("textDocument/rename", this, &Server::rename);
    handler.method("textDocument/prepareCallHierarchy", this, &Server::prepareCalls);
    handler.method("callHierarchy/incomingCalls", this, &Server::incoming);
    handler.method("callHierarchy/outgoingCalls", this, &Server::outgoing);
    handler.method("textDocument/inlayHint", this, &Server::hints);
    handler.method("textDocument/semanticTokens/full", this, &Server::tokens);
    handler.method("textDocument/hover", this, &Server::hover);
    handler.method("textDocument/codeAction", this, &Server::codeAction);
    handler.method("textDocument/formatting", this, &Server::format);
    handler.method("textDocument/rangeFormatting", this, &Server::formatRange);
    if (auto error = transport.run(handler)) {
      llvm::logAllUnhandledErrors(std::move(error), llvm::errs());
      return 1;
    }
    return !shutdown;
  }
};

bool Input::isEndOfInput() const { return server.ended && server.queue.empty(); }
llvm::LogicalResult Input::readStandardMessage(std::string &message) {
  return server.next(message) ? llvm::success() : llvm::failure();
}
} // namespace

int languageServer(StringRef include, StringRef directory) {
  signal(SIGPIPE, SIG_IGN);
  Server server(include, directory);
  std::string error;
  bool changed = false;
  if (!server.project.load(error, changed)) {
    llvm::errs() << error << "\n";
    return 1;
  }
  server.compiler = server.project.otherCompiler();
  if (!server.compiler.empty() && !std::getenv(projectMark)) {
    setenv(projectMark, "1", 1);
    execl(server.compiler.c_str(), "celta", "lsp", server.project.directory.c_str(), nullptr);
  }
  server.index.sync();
  return server.run();
}
