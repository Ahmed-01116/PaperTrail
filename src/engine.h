// engine.h - the PaperTrail engine: explorer tree, documents, commit DAG,
// merge, index, graphs, similarity, blocklist and the testing tools.
// The implementation is split by feature across several .cpp files:
//   engine.cpp    console, parsing, validation, shared helpers
//   explorer.cpp  N-ary tree, path table, ls, stars, props, recycle bin
//   text.cpp      line commands, staging, save, discard, show, authors
//   history.cpp   commits, reference counts, log, view, fork, common (LCA)
//   merge.cpp     merge and conflict resolution
//   search.cpp    B+ tree index upkeep, commit Bloom filters, search,
//                 blocklist, similarity checker, fptest
//   graph.cpp     link graph, embed graph, BFS, DFS cycle check
//   checker.cpp   invariant checker
//   fuzz.cpp      seeded fuzzer
#ifndef PT_ENGINE_H
#define PT_ENGINE_H

#include <string>
#include <iostream>
#include "ds.h"
#include "linetree.h"
#include "bptree.h"
#include "bloom.h"

// ---- limits and tunables --------------------------------------------------
constexpr int MAX_DOCS = 50;
constexpr int MAX_LINES = 5000;
constexpr int MAX_NAME = 32;
constexpr int MAX_AUTHOR = 16;
constexpr int MAX_TEXT = 200;
constexpr int BREADCRUMB_W = 40;
constexpr unsigned long long COMMIT_BLOOM_BITS = 4096 * 8;  // 4 KB
constexpr int COMMIT_BLOOM_K = 3;
constexpr unsigned long long BLOCK_COUNTERS = 1024;
constexpr int BLOCK_K = 3;
constexpr int SHINGLE_W = 3;
constexpr int SIM_K = 7;
constexpr int EMBED_MAX_DEPTH = 8;
// First line of every fuzz_<seed>.txt. It is a comment, so it is skipped as
// a command; run uses it to replay the file in the fuzzer's own setup.
constexpr const char* FUZZ_HEADER =
    "# papertrail fuzz log: replayed in a fresh engine with B+ tree order 3 and the checker on";
constexpr unsigned long long NUM_MAX = 1000000000000000000ULL;  // clamp for parsed numbers
// Practical limits of fptest (documented in README.md and REPORT.md).
constexpr unsigned long long FPTEST_MAX_M = 16777216;  // 2^24 bits or counters
constexpr unsigned long long FPTEST_MAX_K = 1000;
constexpr unsigned long long FPTEST_MAX_N = 1000000;

// ---- operations -----------------------------------------------------------
const int OP_INSERT = 0;
const int OP_DELETE = 1;
const int OP_EDIT = 2;

// One operation. Fields used per type:
//   InsertLine(line, anchor, newText, author)
//   DeleteLine(line, anchor = prevLineID, oldText, oldAuthor) (+ author who deleted)
//   EditLine(line, oldText, newText, oldAuthor, author)
struct Op {
    int type;
    unsigned long long line;
    unsigned long long anchor;
    std::string oldText;
    std::string newText;
    std::string oldAuthor;
    std::string author;
};

// ---- commits --------------------------------------------------------------
struct Commit {
    unsigned long long id;
    Commit* p1;            // first parent
    Commit* p2;            // second parent (merge commits only)
    long tick;
    int depth;
    RingQueue<Op*> ops;    // immutable once the commit is made
    BloomFilter bloom;
    int refs;              // child commits + document heads
    unsigned long long markA, markB; // per-traversal stamps for LCA
    Commit() : id(0), p1(nullptr), p2(nullptr), tick(0), depth(0),
               bloom(COMMIT_BLOOM_BITS, COMMIT_BLOOM_K), refs(0), markA(0), markB(0) {}
};

// ---- graphs ---------------------------------------------------------------
struct Edge {
    unsigned long long other;  // FileID at the other end
    int count;       // how many [[...]] tokens make this edge
};
struct Unres {
    std::string path;  // absolute path the link resolves to
    int count;
};
struct GraphLists {
    DynArray<Edge> out;
    DynArray<Edge> in;
    DynArray<Unres> unres;
};
const int G_LINK = 0;
const int G_EMBED = 1;

// ---- explorer -------------------------------------------------------------
struct Doc;

struct Node {
    std::string name;
    bool folder;
    Node* parent;
    DynArray<Node*> kids;  // creation order
    Doc* doc;              // files only
    unsigned long long seq;  // creation number: keeps kids in creation order after a restore
    Node() : folder(false), parent(nullptr), doc(nullptr), seq(0) {}
};

struct Doc {
    unsigned long long id;
    Node* node;
    DocText text;               // working text
    Commit* head;
    RingQueue<Op*> staged;
    bool starred;
    long modified;
    bool binned;
    GraphLists g[2];
    Doc() : id(0), node(nullptr), head(nullptr), starred(false), modified(0), binned(false) {}
};

struct BinItem {
    int number;
    Node* node;
    Node* parent;          // the original parent folder itself (identity, not path)
    std::string fromPath;  // absolute path of the original parent folder (for messages)
};

// ---- input ----------------------------------------------------------------
// A source of command lines: the keyboard, a script file or the fuzzer.
class LineSource {
public:
    virtual ~LineSource() {}
    virtual bool next(std::string& line) = 0;
    virtual bool isScript() const = 0;  // scripts echo each command
};

class Fuzzer;

class Engine {
    friend class Fuzzer;

public:
    Engine(std::ostream& out, std::ostream& diag, int bplusOrder);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Reads and executes commands until the source ends or exit.
    void runSource(LineSource& src);
    // Runs a script file (papertrail script.txt). Returns false if unreadable.
    bool runFile(const std::string& file);
    // Executes one command line (already counted as a tick).
    void execute(const std::string& line);
    // Prints "invariants: all ok ..." when the checker is on (used by exit).
    void finishChecker();

    bool exitRequested() const { return exitRequested_; }
    int exitCode() const { return exitCode_; }
    bool invariantFailed() const { return invariantFailed_; }
    long checkedCount() const { return checked_; }
    void setCheck(bool on) { checkOn_ = on; checked_ = 0; }
    std::string prompt() const;
    // True if the file is a fuzz log (its first line is FUZZ_HEADER).
    static bool isFuzzLog(const std::string& file);

private:
    // ---- console / parsing (engine.cpp) ----
    void usage(const std::string& syntax);
    bool needDoc();
    bool parseQuoted(const std::string& rest, std::string& text);
    bool readAnswer(std::string& ans);
    void runChecker();
    void cmdAs(const DynArray<std::string>& w, const std::string& line);

    // ---- shared helpers (engine.cpp) ----
    static bool validName(const std::string& s);
    static bool validAuthor(const std::string& s);
    static void tokenize(const std::string& s, DynArray<std::string>& out);
    static void distinctTokens(const std::string& s, DynArray<std::string>& out);
    static std::string extensionOf(const std::string& name);
    static std::string plural(long n, const std::string& one, const std::string& many);
    static std::string lower(const std::string& s);
    // Parses a non-negative decimal number of any length. Values that do not
    // fit are clamped to NUM_MAX. False if s is empty or not all digits.
    static bool parseNumber(const std::string& s, unsigned long long& v);
    // The digits of s without leading zeros, for messages ("007" -> "7").
    static std::string numberText(const std::string& s);
    std::string pathOf(const Node* n) const;
    std::string displayName(const Doc* d) const;
    std::string displayPath(const std::string& absPath) const;
    // Resolves a user path against cwd. Returns the absolute path, or "" if a
    // ".." went above the root (aboveRoot set).
    std::string absolutePath(const std::string& p, bool& aboveRoot) const;
    Node* lookupPath(const std::string& p, bool& aboveRoot) const;
    // Resolves a document argument, printing the right error on failure.
    Doc* resolveDoc(const std::string& arg);
    Node* resolveNode(const std::string& arg);
    Doc* liveDocAt(const std::string& absPath) const;
    long now() const { return tick_; }

    // ---- explorer (explorer.cpp) ----
    void cmdPwd();
    void cmdCd(const std::string& arg);
    void cmdLs(const DynArray<std::string>& w);
    void cmdMkdir(const std::string& name);
    void cmdNew(const std::string& name);
    void cmdOpen(const std::string& arg);
    void cmdStar(const std::string& arg, bool on);
    void cmdProps(const std::string& arg);
    void cmdRm(const std::string& arg);
    void cmdBin();
    void cmdRestore(const std::string& arg);
    void cmdEmptyBin();
    Doc* createDoc(Node* folder, const std::string& name);  // registers, root commit
    void registerPaths(Node* n);     // path table entries for a subtree
    void unregisterPaths(Node* n);
    void collectDocs(Node* n, DynArray<Doc*>& out) const;
    void destroyDoc(Doc* d);         // frees everything a document owns
    void freeSubtree(Node* n, int& docsFreed, DynArray<unsigned long long>& freedIds);
    int liveDocCount() const;
    long docSize(const Doc* d) const;
    // The k-th candidate name for a restore that collides (k = 1, 2, ...).
    static std::string restoredName(const std::string& name, int k);
    bool attached(const Node* n) const;  // true if n hangs under the root (not in the bin)
    void insertInCreationOrder(Node* folder, Node* n);
    Node* childNamed(Node* folder, const std::string& name) const;

    // ---- text and staging (text.cpp) ----
    void stageOp(Op* op);
    void applyOp(DocText& t, const Op& op);        // forward
    void applyInverse(DocText& t, const Op& op);   // backward
    void cmdShow();
    void cmdAuthors();
    void cmdSave();
    void cmdDiscard();
    void warnBlocked(const std::string& text, int lineNo);
    void showEmbeds(const Doc* host, const std::string& text, int level,
                    DynArray<unsigned long long>& expanding);
    int blockedLines(const Doc* d) const;

    // ---- history (history.cpp) ----
    Commit* newCommit(Commit* p1, Commit* p2);
    void addRef(Commit* c) { if (c) ++c->refs; }
    void dropRef(Commit* c);              // cascades frees
    void freeCommit(Commit* c);
    void cmdLog();
    void cmdView(const std::string& arg);
    void cmdFork(const std::string& src, const std::string& newName);
    void cmdCommon(const std::string& a, const std::string& b);
    // Stamps every ancestor of c (all parents); returns the visited list.
    void stampAncestors(Commit* c, bool sideA, unsigned long long stamp, DynArray<Commit*>& seen);
    // LCA of two heads (nullptr if none); fills the "ahead" lists if given.
    Commit* lca(Commit* a, Commit* b, DynArray<Commit*>* aheadA, DynArray<Commit*>* aheadB);
    void savedText(const Doc* d, DocText& out);  // replay of the first-parent chain
    void replayChain(Commit* head, DocText& out);
    static std::string commitAuthors(const Commit* c);

    // ---- merge (merge.cpp) ----
    void cmdMerge(const std::string& incoming, const std::string& current);

    // ---- index, filters, blocklist, similarity (search.cpp) ----
    void indexOp(const Doc* d, const Op& op);
    void addTokensToBloom(BloomFilter& f, const Op& op);
    void copyPostings(unsigned long long from, unsigned long long to);
    void purgePostings(const HashSet<unsigned long long>& files);
    void cmdSearch(const std::string& term);
    void cmdBlock(const std::string& word, bool on);
    void cmdBlocked();
    bool checkToken(const std::string& tok);       // counts avoided lookups
    bool isBlockedQuiet(const std::string& tok) const;
    void cmdSimilar(const DynArray<std::string>& w);
    void cmdFptest(const DynArray<std::string>& w);

    // ---- graphs (graph.cpp) ----
    static void extractRefs(const std::string& text, int kind, DynArray<std::string>& raw);
    std::string resolveRef(const Node* folder, const std::string& raw) const;
    void refsOf(const Doc* d, const std::string& text, int kind,
                DynArray<std::string>& paths) const;
    void incRef(Doc* d, int k, const std::string& path, int by);
    void decRef(Doc* d, int k, const std::string& path, int by);
    void incEdge(Doc* from, Doc* to, int k, int by);
    void decEdge(Doc* from, Doc* to, int k, int by);
    // Applies the graph change of one op; returns false (and rolls back the
    // changes recorded in log) if an embed edge would close a cycle.
    struct RefDelta { std::string path; int delta; };
    void opDeltas(const Doc* d, const Op& op, int k, DynArray<RefDelta>& out) const;
    bool applyEmbedOps(Doc* d, Op* const* ops, int n, DynArray<RefDelta>& log,
                       std::string& cyclePath);
    void rollbackEmbed(Doc* d, DynArray<RefDelta>& log);
    void applyLinkOps(Doc* d, Op* const* ops, int n);
    void graphRemoveDoc(Doc* d);       // on rm
    void graphAddDoc(Doc* d);          // on restore / fork: rescan text
    void resolveUnresolvedFor(Doc* d); // on new / fork / restore
    bool wouldCreateCycle(Doc* u, Doc* v, std::string& cyclePath);
    bool embedGraphAcyclic(std::string* cyclePath);
    void cmdBacklinks();
    void cmdRelated(const std::string& arg);
    void cmdBroken();
    void cmdOrphans();
    void cmdEmbed(const std::string& author, const std::string& target);

    // ---- testing tools ----
    bool verifyAll(std::string& name, std::string& detail);  // checker.cpp
    void cmdFuzz(const std::string& seed, const std::string& count);  // fuzz.cpp
    bool cmdRun(const std::string& file);            // false if no script ran
    bool replayFuzz(const std::string& file);        // fuzz.cpp

    // ---- state ----
    std::ostream& out_;
    std::ostream& diag_;
    Node* root_;
    Node* cwd_;
    Doc* cur_;
    HashMap<std::string, Node*> paths_;     // absolute path -> live node
    HashMap<unsigned long long, Doc*> docsById_;      // FileID -> document
    DynArray<Doc*> docs_;                   // all documents, FileID order
    HashMap<unsigned long long, Commit*> commits_;    // CommitID -> commit
    DynArray<BinItem> bin_;
    BPlusTree index_;
    CountingBloom blockFilter_;
    HashSet<std::string> blocked_;
    long avoided_;
    unsigned long long nextFile_, nextCommit_, nextLine_;
    unsigned long long nextSeq_;  // creation numbers of folder and file nodes
    int nextBin_;
    unsigned long long stamp_;
    long tick_;
    bool checkOn_;
    long checked_;
    bool exitRequested_;
    int exitCode_;
    bool invariantFailed_;
    LineSource* src_;   // where merge answers come from
    int runDepth_;
};

#endif
