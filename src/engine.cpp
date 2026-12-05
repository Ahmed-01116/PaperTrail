// engine.cpp - console loop, command parsing and dispatch, input checks and
// helpers shared by every feature.
#include "engine.h"
#include <fstream>

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------
Engine::Engine(std::ostream& out, std::ostream& diag, int bplusOrder)
    : out_(out), diag_(diag), root_(nullptr), cwd_(nullptr), cur_(nullptr),
      index_(bplusOrder), blockFilter_(BLOCK_COUNTERS, BLOCK_K), avoided_(0),
      nextFile_(1), nextCommit_(1), nextLine_(1), nextSeq_(1), nextBin_(1), stamp_(0), tick_(0),
      checkOn_(false), checked_(0), exitRequested_(false), exitCode_(0),
      invariantFailed_(false), src_(nullptr), runDepth_(0) {
    root_ = new Node;
    root_->name = "root";
    root_->folder = true;
    cwd_ = root_;
    paths_.put("/", root_);
}

Engine::~Engine() {
    // Free every document (this releases the head references, so the commit
    // DAG is freed by the reference-count cascade), then the folder nodes.
    int freedDocs = 0;
    DynArray<unsigned long long> ids;
    for (int i = 0; i < bin_.size(); ++i) freeSubtree(bin_[i].node, freedDocs, ids);
    bin_.clear();
    freeSubtree(root_, freedDocs, ids);
    // Anything left in the commit table would be a bug; free it anyway.
    DynArray<Commit*> rest;
    commits_.forEach([&](const unsigned long long&, Commit* const& c) { rest.push(c); });
    for (int i = 0; i < rest.size(); ++i) freeCommit(rest[i]);
}

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
bool Engine::validName(const std::string& s) {
    if (s.empty() || (int)s.size() > MAX_NAME || s == "." || s == "..") return false;
    for (char c : s) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool Engine::validAuthor(const std::string& s) {
    if (s.empty() || (int)s.size() > MAX_AUTHOR) return false;
    for (char c : s) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!ok) return false;
    }
    return true;
}

// Token = maximal run of English letters and digits, lowercased.
void Engine::tokenize(const std::string& s, DynArray<std::string>& out) {
    std::string cur;
    for (size_t i = 0; i <= s.size(); ++i) {
        char c = i < s.size() ? s[i] : ' ';
        bool letter = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
            letter = true;
        }
        if (letter) {
            cur += c;
        } else if (!cur.empty()) {
            out.push(cur);
            cur.clear();
        }
    }
}

// Tokens of a line without repeats, in order of first appearance
// (a line adds at most one posting per distinct token).
void Engine::distinctTokens(const std::string& s, DynArray<std::string>& out) {
    DynArray<std::string> all;
    tokenize(s, all);
    for (int i = 0; i < all.size(); ++i) {
        bool seen = false;
        for (int j = 0; j < out.size() && !seen; ++j) seen = out[j] == all[i];
        if (!seen) out.push(all[i]);
    }
}

std::string Engine::extensionOf(const std::string& name) {
    size_t dot = name.rfind('.');
    if (dot == std::string::npos) return "";
    return name.substr(dot + 1);
}

std::string Engine::plural(long n, const std::string& one, const std::string& many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

std::string Engine::lower(const std::string& s) {
    std::string r = s;
    for (char& c : r)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return r;
}

bool Engine::parseNumber(const std::string& s, unsigned long long& v) {
    if (s.empty()) return false;
    v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        unsigned long long d = (unsigned long long)(c - '0');
        v = v > (NUM_MAX - d) / 10 ? NUM_MAX : v * 10 + d;  // clamp instead of overflowing
    }
    return true;
}

std::string Engine::numberText(const std::string& s) {
    size_t i = 0;
    while (i + 1 < s.size() && s[i] == '0') ++i;
    return s.substr(i);
}

std::string Engine::pathOf(const Node* n) const {
    if (n == root_) return "/";
    std::string p;
    while (n && n != root_) {
        p = "/" + n->name + p;
        n = n->parent;
    }
    return p;
}

// A document in the current folder is shown by name, any other by path.
std::string Engine::displayName(const Doc* d) const {
    if (d->node->parent == cwd_) return d->node->name;
    return pathOf(d->node);
}

std::string Engine::displayPath(const std::string& absPath) const {
    size_t slash = absPath.rfind('/');
    std::string parent = slash == 0 ? "/" : absPath.substr(0, slash);
    if (parent == pathOf(cwd_)) return absPath.substr(slash + 1);
    return absPath;
}

std::string Engine::absolutePath(const std::string& p, bool& aboveRoot) const {
    aboveRoot = false;
    DynArray<std::string> segs;
    if (p.empty() || p[0] != '/') {
        // Relative: start from the segments of the current folder.
        DynArray<const Node*> chain;
        for (const Node* n = cwd_; n && n != root_; n = n->parent) chain.push(n);
        for (int i = chain.size() - 1; i >= 0; --i) segs.push(chain[i]->name);
    }
    std::string part;
    for (size_t i = 0; i <= p.size(); ++i) {
        if (i == p.size() || p[i] == '/') {
            if (part == "..") {
                if (segs.empty()) {
                    aboveRoot = true;
                    return "";
                }
                segs.popBack();
            } else if (!part.empty() && part != ".") {
                segs.push(part);
            }
            part.clear();
        } else {
            part += p[i];
        }
    }
    if (segs.empty()) return "/";
    std::string r;
    for (int i = 0; i < segs.size(); ++i) r += "/" + segs[i];
    return r;
}

Node* Engine::lookupPath(const std::string& p, bool& aboveRoot) const {
    std::string abs = absolutePath(p, aboveRoot);
    if (aboveRoot) return nullptr;
    Node* const* n = paths_.find(abs);  // O(1) expected
    return n ? *n : nullptr;
}

Node* Engine::resolveNode(const std::string& arg) {
    bool above;
    Node* n = lookupPath(arg, above);
    if (!n) out_ << "error: " << arg << " does not exist\n";
    return n;
}

Doc* Engine::resolveDoc(const std::string& arg) {
    Node* n = resolveNode(arg);
    if (!n) return nullptr;
    if (n->folder) {
        out_ << "error: " << arg << " is a folder, not a document\n";
        return nullptr;
    }
    return n->doc;
}

Doc* Engine::liveDocAt(const std::string& absPath) const {
    Node* const* n = paths_.find(absPath);
    if (!n || (*n)->folder) return nullptr;
    return (*n)->doc;
}

// Breadcrumb: segments joined by " > "; if longer than W, show
// "root > ... > " plus as many trailing segments as fit (at least one).
std::string Engine::prompt() const {
    DynArray<std::string> segs;
    DynArray<const Node*> chain;
    for (const Node* n = cwd_; n && n != root_; n = n->parent) chain.push(n);
    segs.push("root");
    for (int i = chain.size() - 1; i >= 0; --i) segs.push(chain[i]->name);
    if (cur_) segs.push(cur_->node->name);
    std::string full;
    for (int i = 0; i < segs.size(); ++i) full += (i ? " > " : "") + segs[i];
    if ((int)full.size() <= BREADCRUMB_W) return full + " $ ";
    const std::string head = "root > ... > ";
    std::string tail = segs[segs.size() - 1];
    for (int i = segs.size() - 2; i >= 1; --i) {
        std::string cand = segs[i] + " > " + tail;
        if ((int)(head.size() + cand.size()) > BREADCRUMB_W) break;
        tail = cand;
    }
    return head + tail + " $ ";
}

void Engine::usage(const std::string& syntax) { out_ << "error: usage: " << syntax << "\n"; }

bool Engine::needDoc() {
    if (cur_) return true;
    out_ << "error: no document is open\n";
    return false;
}

// ---------------------------------------------------------------------------
// Console loop
// ---------------------------------------------------------------------------
static bool isBlank(const std::string& s) {
    for (char c : s)
        if (c != ' ' && c != '\t') return false;
    return true;
}

static bool isComment(const std::string& s) {
    for (char c : s) {
        if (c == ' ' || c == '\t') continue;
        return c == '#';
    }
    return false;
}

void Engine::runSource(LineSource& src) {
    LineSource* saved = src_;
    src_ = &src;
    std::string line;
    while (!exitRequested_) {
        if (!src.isScript()) {
            out_ << prompt();
            out_.flush();
        }
        if (!src.next(line)) break;
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        if (isBlank(line) || isComment(line)) continue;  // no echo, no tick
        ++tick_;                                          // now() advances per command line
        if (src.isScript()) out_ << prompt() << line << "\n";
        execute(line);
    }
    src_ = saved;
}

class FileSource : public LineSource {
public:
    explicit FileSource(const std::string& f) : in_(f.c_str()) {}
    bool ok() const { return in_.is_open(); }
    bool next(std::string& line) override { return (bool)std::getline(in_, line); }
    bool isScript() const override { return true; }

private:
    std::ifstream in_;
};

bool Engine::runFile(const std::string& file) {
    FileSource fs(file);
    if (!fs.ok()) {
        out_ << "error: cannot open " << file << "\n";
        return false;
    }
    runSource(fs);
    return true;
}

// A fuzz log starts with FUZZ_HEADER.
bool Engine::isFuzzLog(const std::string& file) {
    std::ifstream in(file.c_str());
    std::string first;
    if (!in.is_open() || !std::getline(in, first)) return false;
    if (!first.empty() && first[first.size() - 1] == '\r') first.erase(first.size() - 1);
    return first == FUZZ_HEADER;
}

// Replays a fuzz log exactly as the fuzzer ran it: a fresh, empty engine with
// B+ tree order 3 and the checker on, so ticks, IDs, tree shapes and the
// commands checked are the same. Its transcript is printed; the current
// engine is not changed.
bool Engine::replayFuzz(const std::string& file) {
    FileSource fs(file);
    if (!fs.ok()) {
        out_ << "error: cannot open " << file << "\n";
        return false;
    }
    out_ << "replaying " << file << " in a fresh engine (B+ tree order " << BPLUS_FUZZ_ORDER
         << ", checker on)\n";
    Engine sub(out_, diag_, BPLUS_FUZZ_ORDER);
    sub.setCheck(true);
    sub.runDepth_ = runDepth_ + 1;
    sub.runSource(fs);
    if (!sub.invariantFailed()) sub.finishChecker();
    out_ << "end of replay of " << file << "\n";
    return true;
}

// Returns true if a script was actually run.
bool Engine::cmdRun(const std::string& file) {
    if (runDepth_ >= 8) {
        out_ << "error: scripts nested too deeply\n";
        return false;
    }
    if (isFuzzLog(file)) return replayFuzz(file);  // fresh engine, as the fuzzer ran it
    ++runDepth_;
    bool ran = runFile(file);
    --runDepth_;
    return ran;
}

// Reads one merge answer from the current source. Blank and comment lines are
// skipped; answers do not advance the tick. False when the source ends.
bool Engine::readAnswer(std::string& ans) {
    if (!src_) return false;
    while (src_->next(ans)) {
        if (!ans.empty() && ans[ans.size() - 1] == '\r') ans.erase(ans.size() - 1);
        if (src_->isScript() && (isBlank(ans) || isComment(ans))) continue;
        // trim
        size_t a = 0, b = ans.size();
        while (a < b && (ans[a] == ' ' || ans[a] == '\t')) ++a;
        while (b > a && (ans[b - 1] == ' ' || ans[b - 1] == '\t')) --b;
        ans = ans.substr(a, b - a);
        if (src_->isScript()) out_ << ans << "\n";
        return true;
    }
    if (src_->isScript() || true) out_ << "\n";
    return false;
}

void Engine::finishChecker() {
    if (!checkOn_) return;
    out_ << "invariants: all ok (checked after " << checked_ << " commands)\n";
    checkOn_ = false;
}

void Engine::runChecker() {
    std::string name, detail;
    if (!verifyAll(name, detail)) {
        diag_ << "INVARIANT FAILED: " << name << ": " << detail << "\n";
        invariantFailed_ = true;
        exitRequested_ = true;
        exitCode_ = 2;
        checkOn_ = false;
        return;
    }
    ++checked_;
}

// Splits a command line into words, remembering where each word starts.
static void splitWords(const std::string& line, DynArray<std::string>& w, DynArray<int>& at) {
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i >= line.size()) break;
        size_t s = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
        w.push(line.substr(s, i - s));
        at.push((int)s);
    }
}

void Engine::execute(const std::string& line) {
    DynArray<std::string> w;
    DynArray<int> at;
    splitWords(line, w, at);
    if (w.empty()) return;
    const std::string& c = w[0];
    int n = w.size() - 1;  // argument count
    bool checkerCmd = false;

    if (c == "pwd") {
        if (n != 0) usage("pwd");
        else cmdPwd();
    } else if (c == "cd") {
        if (n != 1) usage("cd <path>");
        else cmdCd(w[1]);
    } else if (c == "ls") {
        cmdLs(w);
    } else if (c == "mkdir") {
        if (n != 1) usage("mkdir <name>");
        else cmdMkdir(w[1]);
    } else if (c == "new") {
        if (n != 1) usage("new <name>");
        else cmdNew(w[1]);
    } else if (c == "open") {
        if (n != 1) usage("open <name>");
        else cmdOpen(w[1]);
    } else if (c == "star" || c == "unstar") {
        if (n != 1) usage(c + " <name>");
        else cmdStar(w[1], c == "star");
    } else if (c == "props") {
        if (n != 1) usage("props <name>");
        else cmdProps(w[1]);
    } else if (c == "rm") {
        if (n != 1) usage("rm <name>");
        else cmdRm(w[1]);
    } else if (c == "bin") {
        if (n != 0) usage("bin");
        else cmdBin();
    } else if (c == "restore") {
        if (n != 1) usage("restore <n>");
        else cmdRestore(w[1]);
    } else if (c == "emptybin") {
        if (n != 0) usage("emptybin");
        else cmdEmptyBin();
    } else if (c == "as") {
        cmdAs(w, line.substr(0));
        (void)at;
    } else if (c == "show") {
        if (n != 0) usage("show");
        else cmdShow();
    } else if (c == "authors") {
        if (n != 0) usage("authors");
        else cmdAuthors();
    } else if (c == "save") {
        if (n != 0) usage("save");
        else cmdSave();
    } else if (c == "discard") {
        if (n != 0) usage("discard");
        else cmdDiscard();
    } else if (c == "log") {
        if (n != 0) usage("log");
        else cmdLog();
    } else if (c == "view") {
        if (n != 1) usage("view <commit>");
        else cmdView(w[1]);
    } else if (c == "fork") {
        if (n != 2) usage("fork <doc> <new-name>");
        else cmdFork(w[1], w[2]);
    } else if (c == "common") {
        if (n != 2) usage("common <doc1> <doc2>");
        else cmdCommon(w[1], w[2]);
    } else if (c == "merge") {
        if (n != 3 || w[2] != "into") usage("merge <incoming> into <current>");
        else cmdMerge(w[1], w[3]);
    } else if (c == "search") {
        if (n == 0) usage("search <word> or search <prefix>*");
        else if (n > 1) out_ << "error: search takes one word or a prefix ending in *\n";
        else cmdSearch(w[1]);
    } else if (c == "backlinks") {
        if (n != 0) usage("backlinks");
        else cmdBacklinks();
    } else if (c == "related") {
        if (n != 1) usage("related <h>");
        else cmdRelated(w[1]);
    } else if (c == "broken") {
        if (n != 0) usage("broken");
        else cmdBroken();
    } else if (c == "orphans") {
        if (n != 0) usage("orphans");
        else cmdOrphans();
    } else if (c == "similar") {
        if (n < 1 || n > 2) usage("similar <k> [percent]");
        else cmdSimilar(w);
    } else if (c == "block" || c == "unblock") {
        if (n != 1) usage(c + " <word>");
        else cmdBlock(w[1], c == "block");
    } else if (c == "blocked") {
        if (n != 0) usage("blocked");
        else cmdBlocked();
    } else if (c == "fptest") {
        if (n != 4) usage("fptest <bloom|counting> <m> <k> <n>");
        else cmdFptest(w);
    } else if (c == "check") {
        if (n != 1 || (w[1] != "on" && w[1] != "off")) {
            usage("check on|off");  // a failed command is checked like any other
        } else if (w[1] == "on") {
            checkerCmd = true;  // check on and check off themselves are not counted
            checkOn_ = true;
            checked_ = 0;
        } else {
            checkerCmd = true;
            out_ << "invariants: all ok (checked after " << checked_ << " commands)\n";
            checkOn_ = false;
        }
    } else if (c == "fuzz") {
        if (n != 2) usage("fuzz <seed> <count>");
        else cmdFuzz(w[1], w[2]);
    } else if (c == "run") {
        if (n != 1) usage("run <file>");
        // When a script ran, its own commands were checked one by one. A run
        // that failed (usage error, missing file) is checked like any command.
        else checkerCmd = cmdRun(w[1]);
    } else if (c == "exit") {
        if (n != 0) {
            usage("exit");  // checked: it failed and the program keeps running
        } else {
            checkerCmd = true;
            finishChecker();
            exitRequested_ = true;
        }
    } else {
        out_ << "error: unknown command \"" << c << "\"\n";
    }
    if (checkOn_ && !checkerCmd && !exitRequested_) runChecker();
}

// ---------------------------------------------------------------------------
// as <author> add|insert|edit|delete|embed ...
// ---------------------------------------------------------------------------

// Parses "text" (with \" for a quote). Returns 0 ok, 1 usage, 2 no quotes,
// 3 too long.
static int parseQuotedText(const std::string& rest, std::string& text) {
    text.clear();
    if (rest.empty()) return 1;
    if (rest[0] != '"') return 2;
    size_t i = 1;
    bool closed = false;
    while (i < rest.size()) {
        if (rest[i] == '\\' && i + 1 < rest.size() && rest[i + 1] == '"') {
            text += '"';
            i += 2;
        } else if (rest[i] == '"') {
            closed = true;
            ++i;
            break;
        } else {
            text += rest[i++];
        }
    }
    if (!closed) return 2;
    for (; i < rest.size(); ++i)
        if (rest[i] != ' ' && rest[i] != '\t') return 1;  // junk after the closing quote
    if ((int)text.size() > MAX_TEXT) return 3;
    return 0;
}

// Returns the part of line that starts at word index idx (or "" if none).
static std::string restFrom(const std::string& line, int idx) {
    size_t i = 0;
    int word = -1;
    bool inWord = false;
    for (; i < line.size(); ++i) {
        bool sp = line[i] == ' ' || line[i] == '\t';
        if (!sp && !inWord) {
            ++word;
            if (word == idx) return line.substr(i);
        }
        inWord = !sp;
    }
    return "";
}

void Engine::cmdAs(const DynArray<std::string>& w, const std::string& line) {
    const char* generic = "as <author> add|insert|edit|delete|embed ...";
    if (w.size() < 3) {
        usage(generic);
        return;
    }
    const std::string& author = w[1];
    const std::string& verb = w[2];
    std::string text;
    unsigned long long num = 0;  // line number, any length (clamped by parseNumber)
    int rc = 0;
    if (verb == "add") {
        rc = parseQuotedText(restFrom(line, 3), text);
        if (rc == 1) { usage("as <author> add \"text\""); return; }
    } else if (verb == "insert" || verb == "edit") {
        std::string syn = "as <author> " + verb + " <n> \"text\"";
        if (w.size() < 5 || !parseNumber(w[3], num)) { usage(syn); return; }
        rc = parseQuotedText(restFrom(line, 4), text);
        if (rc == 1) { usage(syn); return; }
    } else if (verb == "delete") {
        if (w.size() != 4 || !parseNumber(w[3], num)) { usage("as <author> delete <n>"); return; }
    } else if (verb == "embed") {
        if (w.size() != 4) { usage("as <author> embed <name>"); return; }
    } else {
        usage(generic);
        return;
    }
    if (rc == 2) { out_ << "error: text must be inside double quotes\n"; return; }
    if (rc == 3) { out_ << "error: line text is longer than " << MAX_TEXT << " characters\n"; return; }
    if (!validAuthor(author)) { out_ << "error: invalid author \"" << author << "\"\n"; return; }
    if (!needDoc()) return;

    DocText& t = cur_->text;
    int lines = t.lines();
    if (verb == "embed") {
        cmdEmbed(author, w[3]);
        return;
    }
    if (verb == "add" || verb == "insert") {
        if (verb == "insert" && (num < 1 || num > (unsigned long long)lines + 1)) {
            out_ << "error: cannot insert at line " << numberText(w[3]) << " (the document has "
                 << plural(lines, "line", "lines") << "; use 1 to " << lines + 1 << ")\n";
            return;
        }
        if (lines >= MAX_LINES) {
            out_ << "error: limit of " << MAX_LINES << " lines per document reached\n";
            return;
        }
        long pos = verb == "add" ? lines + 1 : (long)num;  // the new line's number
        LineNode* anchor = pos > 1 ? t.tree.select((int)pos - 1) : nullptr;
        Op* op = new Op;
        op->type = OP_INSERT;
        op->line = nextLine_++;
        op->anchor = anchor ? anchor->id : 0;
        op->newText = text;
        op->author = author;
        stageOp(op);
        warnBlocked(text, (int)pos);
        return;
    }
    if (num < 1 || num > (unsigned long long)lines) {
        out_ << "error: line " << numberText(w[3]) << " does not exist (the document has "
             << plural(lines, "line", "lines") << ")\n";
        return;
    }
    LineNode* node = t.tree.select((int)num);  // line number -> LineID
    Op* op = new Op;
    op->line = node->id;
    op->oldText = node->text;
    op->oldAuthor = node->author;
    op->author = author;
    if (verb == "edit") {
        op->type = OP_EDIT;
        op->newText = text;
        op->anchor = 0;
        stageOp(op);
        warnBlocked(text, (int)num);
    } else {
        op->type = OP_DELETE;
        LineNode* prev = num > 1 ? t.tree.select((int)num - 1) : nullptr;
        op->anchor = prev ? prev->id : 0;
        stageOp(op);
    }
}
