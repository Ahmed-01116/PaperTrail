// history.cpp - commit DAG: creation, reference counting with cascading
// frees, log, view, fork and the lowest common ancestor.
#include "engine.h"

// Creates a commit with the given parents. depth = 1 + larger parent depth,
// tick = now(), Bloom filter = parent's (or OR of both parents). Each parent
// gains one reference (a child). The caller adds the head reference.
Commit* Engine::newCommit(Commit* p1, Commit* p2) {
    Commit* c = new Commit;
    c->id = nextCommit_++;
    c->p1 = p1;
    c->p2 = p2;
    c->tick = now();
    int d = 0;
    if (p1) d = p1->depth + 1;
    if (p2 && p2->depth + 1 > d) d = p2->depth + 1;
    c->depth = d;
    if (p1) c->bloom.orWith(p1->bloom);  // empty filter OR parent = copy
    if (p2) c->bloom.orWith(p2->bloom);
    addRef(p1);
    addRef(p2);
    commits_.put(c->id, c);
    return c;
}

void Engine::freeCommit(Commit* c) {
    for (int i = 0; i < c->ops.size(); ++i) delete c->ops.get(i);
    commits_.remove(c->id);
    delete c;
}

// Drops one reference; a commit reaching 0 is freed and its parents lose a
// reference in turn (iterative cascade with an explicit stack).
void Engine::dropRef(Commit* c) {
    Stack<Commit*> st;
    if (c) st.push(c);
    while (!st.empty()) {
        Commit* x = st.pop();
        if (--x->refs > 0) continue;
        Commit* a = x->p1;
        Commit* b = x->p2;
        freeCommit(x);
        if (a) st.push(a);
        if (b) st.push(b);
    }
}

std::string Engine::commitAuthors(const Commit* c) {
    DynArray<std::string> names;
    for (int i = 0; i < c->ops.size(); ++i) {
        const std::string& a = c->ops.get(i)->author;
        if (a.empty()) continue;
        bool seen = false;
        for (int j = 0; j < names.size() && !seen; ++j) seen = names[j] == a;
        if (!seen) names.push(a);
    }
    std::string r;
    for (int i = 0; i < names.size(); ++i) r += (i ? ", " : "") + names[i];
    return r;
}

static std::string pad(const std::string& s, int w) {
    std::string r = s;
    while ((int)r.size() < w) r += ' ';
    return r;
}

// log: the first-parent chain from the head to the root.
void Engine::cmdLog() {
    if (!needDoc()) return;
    for (Commit* c = cur_->head; c; c = c->p1) {
        std::string left = pad("c" + std::to_string(c->id) + " t=" + std::to_string(c->tick), 10);
        if (!c->p1 && !c->p2) {
            out_ << left << " depth " << c->depth << " root\n";
            continue;
        }
        std::string mid = pad(left + " depth " + std::to_string(c->depth) + " ops " +
                                  std::to_string(c->ops.size()), 36);
        std::string authors = commitAuthors(c);
        out_ << mid;
        if (c->p2) out_ << "merges c" << c->p2->id << " ";
        if (!authors.empty()) out_ << "authors " << authors;
        out_ << "\n";
    }
}

// Rebuilds the text at commit head: walk the first parents pushing each
// commit, then pop them oldest-first and apply their ops to an empty tree.
void Engine::replayChain(Commit* head, DocText& out) {
    out.clear();
    Stack<Commit*> st;
    for (Commit* c = head; c; c = c->p1) st.push(c);
    while (!st.empty()) {
        Commit* c = st.pop();
        for (int i = 0; i < c->ops.size(); ++i) applyOp(out, *c->ops.get(i));
    }
}

void Engine::savedText(const Doc* d, DocText& out) { replayChain(d->head, out); }

static bool parseCommitId(const std::string& s, unsigned long long& id) {
    if (s.size() < 2 || s.size() > 15 || s[0] != 'c') return false;
    id = 0;
    for (size_t i = 1; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        id = id * 10 + (unsigned long long)(s[i] - '0');
    }
    return true;
}

void Engine::cmdView(const std::string& arg) {
    unsigned long long id;
    if (!parseCommitId(arg, id)) {
        usage("view <commit>");
        return;
    }
    if (!needDoc()) return;
    Commit* target = nullptr;
    for (Commit* c = cur_->head; c && !target; c = c->p1)
        if (c->id == id) target = c;
    if (!target) {
        out_ << "error: " << arg << " is not in the first-parent history of " << cur_->node->name << "\n";
        return;
    }
    DocText t;
    replayChain(target, t);
    out_ << "view " << arg << " (read-only, " << plural(t.lines(), "line", "lines") << ")\n";
    int k = 0;
    t.forEachLine([&](LineNode* n) { out_ << ++k << " [" << n->author << "] " << n->text << "\n"; });
}

// ---------------------------------------------------------------------------
// fork <doc> <new-name>
// ---------------------------------------------------------------------------
void Engine::cmdFork(const std::string& srcArg, const std::string& newName) {
    Doc* src = resolveDoc(srcArg);
    if (!src) return;
    if (src->staged.size() > 0) {
        out_ << "error: " << displayName(src) << " has staged changes; save or discard first\n";
        return;
    }
    if (!validName(newName)) {
        out_ << "error: invalid name \"" << newName << "\"\n";
        return;
    }
    Node* folder = src->node->parent;
    if (childNamed(folder, newName)) {
        out_ << "error: " << newName << " already exists in " << pathOf(folder) << "\n";
        return;
    }
    if (docs_.size() >= MAX_DOCS) {
        out_ << "error: limit of " << MAX_DOCS << " documents reached\n";
        return;
    }
    Node* n = new Node;
    n->name = newName;
    n->parent = folder;
    n->seq = nextSeq_++;
    Doc* d = new Doc;
    d->id = nextFile_++;
    d->node = n;
    n->doc = d;
    d->text.copyFrom(src->text);  // deep copy, same shape, same LineIDs
    d->head = src->head;          // shares the head commit
    addRef(d->head);
    d->modified = now();
    folder->kids.push(n);
    paths_.put(pathOf(n), n);
    docsById_.put(d->id, d);
    docs_.push(d);
    copyPostings(src->id, d->id);
    graphAddDoc(d);  // same text, same folder: same edges as the source
    if (!embedGraphAcyclic(nullptr)) {
        graphRemoveDoc(d);
        paths_.remove(pathOf(n));
        folder->kids.removeAt(folder->kids.size() - 1);
        HashSet<unsigned long long> gone;
        gone.add(d->id);
        purgePostings(gone);
        unsigned long long forkId = d->id;
        nextSeq_ = n->seq;
        destroyDoc(d);
        delete n;
        nextFile_ = forkId;  // a failed command changes nothing, the FileID counter included
        out_ << "error: fork rejected, it would create an embed cycle\n";
        return;
    }
    out_ << "created " << newName << " (F" << d->id << ") as a fork of " << src->node->name
         << " at c" << d->head->id << "\n";
}

// ---------------------------------------------------------------------------
// LCA by stamping
// ---------------------------------------------------------------------------
void Engine::stampAncestors(Commit* c, bool sideA, unsigned long long stamp, DynArray<Commit*>& seen) {
    Stack<Commit*> st;
    if (c) st.push(c);
    while (!st.empty()) {
        Commit* x = st.pop();
        unsigned long long& mark = sideA ? x->markA : x->markB;
        if (mark == stamp) continue;  // already visited in this traversal
        mark = stamp;
        seen.push(x);
        if (x->p1) st.push(x->p1);
        if (x->p2) st.push(x->p2);
    }
}

// The deepest commit stamped by both heads (ties: lowest CommitID).
Commit* Engine::lca(Commit* a, Commit* b, DynArray<Commit*>* aheadA, DynArray<Commit*>* aheadB) {
    unsigned long long sa = ++stamp_, sb = ++stamp_;
    DynArray<Commit*> seenA, seenB;
    stampAncestors(a, true, sa, seenA);
    stampAncestors(b, false, sb, seenB);
    Commit* best = nullptr;
    for (int i = 0; i < seenA.size(); ++i) {
        Commit* c = seenA[i];
        if (c->markB != sb) {
            if (aheadA) aheadA->push(c);
            continue;
        }
        if (!best || c->depth > best->depth || (c->depth == best->depth && c->id < best->id))
            best = c;
    }
    if (aheadB)
        for (int i = 0; i < seenB.size(); ++i)
            if (seenB[i]->markA != sa) aheadB->push(seenB[i]);
    return best;
}

static std::string commitList(DynArray<Commit*>& cs) {
    stableSort(cs, [](Commit* x, Commit* y) { return x->id > y->id; });  // newest first
    std::string r;
    for (int i = 0; i < cs.size(); ++i) r += (i ? ", c" : "c") + std::to_string(cs[i]->id);
    return r;
}

void Engine::cmdCommon(const std::string& a, const std::string& b) {
    Doc* da = resolveDoc(a);
    if (!da) return;
    Doc* db = resolveDoc(b);
    if (!db) return;
    DynArray<Commit*> aheadA, aheadB;
    Commit* base = lca(da->head, db->head, &aheadA, &aheadB);
    if (!base) {
        out_ << "error: " << displayName(da) << " and " << displayName(db)
             << " share no common ancestor\n";
        return;
    }
    out_ << "common ancestor: c" << base->id << " (depth " << base->depth << ")\n";
    out_ << displayName(da) << " is " << plural(aheadA.size(), "commit", "commits") << " ahead";
    if (aheadA.size()) out_ << " (" << commitList(aheadA) << ")";
    out_ << "\n";
    out_ << displayName(db) << " is " << plural(aheadB.size(), "commit", "commits") << " ahead";
    if (aheadB.size()) out_ << " (" << commitList(aheadB) << ")";
    out_ << "\n";
}
