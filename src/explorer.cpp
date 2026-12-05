// explorer.cpp - the N-ary folder tree, the path table, listings, stars,
// properties and the recycle bin.
#include "engine.h"
using namespace std;
static string padRight(const string& s, int w) {
    string r = s;
    //to make hte output alligned we add spaces to the right of the string until
    //it reaches the desired width
    while ((int)r.size() < w){
        r += ' ';
    }
    return r;
}

static string padLeft(const string& s, int w) {
    string r = s;
    //to make hte output alligned we add spaces to the left as well 
    while ((int)r.size() < w){
        r = " " + r;
    }
    return r;
}
// mkdir / new / restore
Node* Engine::childNamed(Node* folder, const string& name) const {
    //This is used to find the name of the child in the folder
    for (int i = 0; i < folder->kids.size(); ++i)
        if (folder->kids[i]->name == name){ //Thsi is the comparision that finds the child
             return folder->kids[i];  // case-sensitive
        }
    return nullptr;
}

void Engine::registerPaths(Node* n) {
    paths_.put(pathOf(n), n);   // is node ko path table ma dalo 
    for (int i = 0; i < n->kids.size(); ++i) {
        registerPaths(n->kids[i]); // phir har bacha ka lia yeh function call karo
    }
}

void Engine::unregisterPaths(Node* n) {
    paths_.remove(pathOf(n));  // ya node ko path table sa nikalta ha 
    for (int i = 0; i < n->kids.size(); ++i){
        unregisterPaths(n->kids[i]); // phir har bancah ka lia yah function call kro
    }
}

void Engine::collectDocs(Node* n, DynArray<Doc*>& out) const {
    // This gives the list of all documents in the subtree rooted at n, in creation order.
    if (n->doc) 
        out.push(n->doc);  
    for (int i = 0; i < n->kids.size(); ++i) {
        collectDocs(n->kids[i], out);
    }
}

int Engine::liveDocCount() const {
    int n = 0;
    // Jo documents binned nai ha unka count return karta ha
    for (int i = 0; i < docs_.size(); ++i)
        if (!docs_[i]->binned) 
                    ++n;
    return n;
}

long Engine::docSize(const Doc* d) const {
    long s = 0;
    d->text.forEachLine([&](LineNode* n) {
        s += (long)n->text.size() + 1; });// +1 for the newline
    return s;
}

void Engine::cmdPwd() {
     out_ << pathOf(cwd_) << "\n"; 
}

void Engine::cmdCd(const string& arg) {
    bool above;
    Node* n = lookupPath(arg, above);
    if (above) {
        out_ << "error: already at the root\n";
        return;
    }
    if (!n) {
        out_ << "error: " << arg << " does not exist\n";
        return;
    }
    if (!n->folder) {
        out_ << "error: " << arg << " is not a folder\n";
        return;
    }
    cwd_ = n;
    cur_ = nullptr;  // closes the document without saving or discarding
}

void Engine::cmdMkdir(const string& name) {
    if (!validName(name)) {
        out_ << "error: invalid name \"" << name << "\"\n";
        return;
    }
    if (childNamed(cwd_, name)) {
        out_ << "error: " << name << " already exists in " << pathOf(cwd_) << "\n";
        return;
    }
    Node* n = new Node;
    n->name = name;
    n->folder = true;
    n->parent = cwd_;
    n->seq = nextSeq_++;
    cwd_->kids.push(n);
    paths_.put(pathOf(n), n);
}

Doc* Engine::createDoc(Node* folder, const string& name) {
    Node* n = new Node;
    n->name = name;
    n->folder = false;
    n->parent = folder;
    n->seq = nextSeq_++;
    Doc* d = new Doc;
    d->id = nextFile_++;
    d->node = n;
    n->doc = d;
    d->head = newCommit(nullptr, nullptr);  // root commit: no ops, depth 0
    addRef(d->head);
    d->modified = now();
    folder->kids.push(n);
    paths_.put(pathOf(n), n);
    docsById_.put(d->id, d);
    docs_.push(d);
    return d;
}

void Engine::cmdNew(const string& name) {
    if (!validName(name)) {
        out_ << "error: invalid name \"" << name << "\"\n";
        return;
    }
    if (childNamed(cwd_, name)) {
        out_ << "error: " << name << " already exists in " << pathOf(cwd_) << "\n";
        return;
    }
    if (docs_.size() >= MAX_DOCS) {  // binned documents count too
        out_ << "error: limit of " << MAX_DOCS << " documents reached\n";
        return;
    }
    Doc* d = createDoc(cwd_, name);
    resolveUnresolvedFor(d);  // links waiting for this name now resolve
    out_ << "created " << name << " (F" << d->id << ")\n";
}

void Engine::cmdOpen(const string& arg) {
    Doc* d = resolveDoc(arg);
    if (!d) return;
    cwd_ = d->node->parent;
    cur_ = d;
}

void Engine::cmdStar(const string& arg, bool on) {
    Node* n = resolveNode(arg);
    if (!n) return;
    if (n->folder) {
        out_ << "error: only files can be starred\n";
        return;
    }
    if (on && n->doc->starred) {
        out_ << "error: " << n->name << " is already starred\n";
        return;
    }
    if (!on && !n->doc->starred) {
        out_ << "error: " << n->name << " is not starred\n";
        return;
    }
    n->doc->starred = on;
}

void Engine::cmdProps(const string& arg) {
    Node* n = resolveNode(arg);
    if (!n) return;
    if (n->folder) {
        out_ << "error: only files have properties\n";
        return;
    }
    Doc* d = n->doc;
    string ext = extensionOf(n->name);
    out_ << "name: " << n->name << "\n";
    out_ << "extension: " << (ext.empty() ? "(none)" : "." + ext) << "\n";
    out_ << "lines: " << d->text.lines() << "\n";
    out_ << "size: " << docSize(d) << " bytes\n";
    out_ << "last modified: t=" << d->modified << "\n";
    out_ << "starred: " << (d->starred ? "yes" : "no") << "\n";
}

// ---------------------------------------------------------------------------
// ls [name|modified|size|ext] [asc|desc]
// Order: starred files (active sort), folders (A to Z), other files (active sort).
// ---------------------------------------------------------------------------
struct LsEntry {
    Node* node;
    long size;
    long modified;
    string ext;
};

void Engine::cmdLs(const DynArray<string>& w) {
    const char* syn = "ls [name|modified|size|ext] [asc|desc]";
    string key = "name";
    bool desc = false;
    int i = 1;
    if (i < w.size() && (w[i] == "name" || w[i] == "modified" || w[i] == "size" || w[i] == "ext"))
        key = w[i++];
    if (i < w.size() && (w[i] == "asc" || w[i] == "desc")) desc = w[i++] == "desc";
    if (i != w.size()) {
        usage(syn);
        return;
    }
    DynArray<LsEntry> starred, plain;
    DynArray<Node*> folders;
    for (int k = 0; k < cwd_->kids.size(); ++k) {
        Node* n = cwd_->kids[k];
        if (n->folder) {
            folders.push(n);
            continue;
        }
        LsEntry e;
        e.node = n;
        e.size = docSize(n->doc);
        e.modified = n->doc->modified;
        e.ext = extensionOf(n->name);
        (n->doc->starred ? starred : plain).push(e);
    }
    // Comparison by the active key; descending reverses the comparison only.
    auto cmp = [&key](const LsEntry& a, const LsEntry& b) -> int {
        if (key == "modified") return a.modified < b.modified ? -1 : (a.modified > b.modified ? 1 : 0);
        if (key == "size") return a.size < b.size ? -1 : (a.size > b.size ? 1 : 0);
        if (key == "ext") return ciCompare(a.ext, b.ext);
        return ciCompare(a.node->name, b.node->name);
    };
    auto less = [&](const LsEntry& a, const LsEntry& b) { return desc ? cmp(b, a) < 0 : cmp(a, b) < 0; };
    stableSort(starred, less);
    stableSort(plain, less);
    stableSort(folders, [](Node* a, Node* b) { return ciCompare(a->name, b->name) < 0; });

    auto printFile = [&](const LsEntry& e, bool star) {
        out_ << (star ? "* " : "  ") << padRight(e.node->name, 17)
             << padLeft(plural(e.node->doc->text.lines(), "line", "lines"), 11)
             << padLeft(to_string(e.size) + " B", 10) << "    t=" << e.modified << "\n";
    };
    for (int k = 0; k < starred.size(); ++k) printFile(starred[k], true);
    for (int k = 0; k < folders.size(); ++k) out_ << "  " << folders[k]->name << "/\n";
    for (int k = 0; k < plain.size(); ++k) printFile(plain[k], false);
}

// ---------------------------------------------------------------------------
// Recycle bin
// ---------------------------------------------------------------------------
void Engine::cmdRm(const string& arg) {
    Node* n = resolveNode(arg);
    if (!n) return;
    if (n == root_) {
        out_ << "error: the root cannot be removed\n";
        return;
    }
    for (Node* x = cwd_; x; x = x->parent) {
        if (x == n) {
            out_ << "error: cannot remove the current folder or one of its parents\n";
            return;
        }
    }
    DynArray<Doc*> docs;
    collectDocs(n, docs);
    for (int i = 0; i < docs.size(); ++i) {
        if (docs[i]->staged.size() > 0) {
            out_ << "error: " << displayName(docs[i]) << " has staged changes; save or discard first\n";
            return;
        }
    }
    // Remove the documents from both graphs while their paths still exist:
    // links that pointed at them become unresolved.
    for (int i = 0; i < docs.size(); ++i) graphRemoveDoc(docs[i]);
    for (int i = 0; i < docs.size(); ++i) {
        docs[i]->binned = true;
        if (cur_ == docs[i]) cur_ = nullptr;
    }
    BinItem item;
    item.number = nextBin_++;
    item.node = n;
    item.parent = n->parent;  // remember the folder itself, not only its path
    item.fromPath = pathOf(n->parent);
    unregisterPaths(n);
    Node* p = n->parent;
    for (int i = 0; i < p->kids.size(); ++i) {
        if (p->kids[i] == n) {
            p->kids.removeAt(i);
            break;
        }
    }
    n->parent = nullptr;
    bin_.push(item);
    out_ << "moved " << n->name << (n->folder ? "/" : "") << " to the recycle bin as item "
         << item.number << "\n";
}

void Engine::cmdBin() {
    if (bin_.empty()) {
        out_ << "the bin is empty\n";
        return;
    }
    for (int i = 0; i < bin_.size(); ++i) {
        const BinItem& b = bin_[i];
        string label = b.node->name + (b.node->folder ? "/" : "");
        out_ << b.number << " " << padRight(label, 14) << " from " << b.fromPath;
        if (b.node->folder) {
            DynArray<Doc*> docs;
            collectDocs(b.node, docs);
            out_ << "   (" << plural(docs.size(), "document", "documents") << ")";
        }
        out_ << "\n";
    }
}

// The k-th candidate name when a restored name is taken: "_restored" is
// inserted before the extension k times (draft.txt -> draft_restored.txt ->
// draft_restored_restored.txt). The extension is the text from the last dot,
// as in props, so .env becomes _restored.env. A name may have at most MAX_NAME
// characters, so the part before the extension is shortened from its end when
// needed. If k copies of "_restored" cannot fit, "_restored<k>" is used; if the
// extension itself leaves no room, the whole name is treated as the stem.
string Engine::restoredName(const string& name, int k) {
    const string tag = "_restored";
    size_t dot = name.rfind('.');
    string stem = dot == string::npos ? name : name.substr(0, dot);
    string ext = dot == string::npos ? "" : name.substr(dot);
    string repeated;
    for (int i = 0; i < k; ++i) repeated += tag;
    string numbered = tag + to_string(k);
    string mark = (int)(repeated.size() + ext.size()) <= MAX_NAME ? repeated : numbered;
    if ((int)(mark.size() + ext.size()) > MAX_NAME) {  // extension too long to keep
        stem = name;
        ext = "";
        mark = (int)repeated.size() < MAX_NAME ? repeated : numbered;
    }
    size_t room = (size_t)MAX_NAME - mark.size() - ext.size();
    if (stem.size() > room) stem = stem.substr(0, room);
    return stem + mark + ext;
}

bool Engine::attached(const Node* n) const {
    for (const Node* x = n; x; x = x->parent)
        if (x == root_) return true;
    return false;  // the top of a binned subtree has no parent
}

// Puts n among folder's children by creation number, so a restored item
// takes back its original place in creation order (ls ties depend on it).
void Engine::insertInCreationOrder(Node* folder, Node* n) {
    int i = 0;
    while (i < folder->kids.size() && folder->kids[i]->seq < n->seq) ++i;
    folder->kids.insertAt(i, n);
}

void Engine::cmdRestore(const string& arg) {
    unsigned long long num = 0;
    if (!parseNumber(arg, num)) {
        usage("restore <n>");
        return;
    }
    int idx = -1;
    for (int i = 0; i < bin_.size(); ++i)
        if ((unsigned long long)bin_[i].number == num) idx = i;
    if (idx < 0) {
        out_ << "error: the bin has no item " << numberText(arg) << "\n";
        return;
    }
    BinItem item = bin_[idx];
    Node* n = item.node;
    // The original folder is available only if that same folder is still in
    // the tree. A new folder created later with the same path does not count.
    Node* parent = attached(item.parent) ? item.parent : nullptr;
    bool folderGone = parent == nullptr;
    if (folderGone) parent = root_;
    string origName = n->name;
    string name = origName;
    for (int k = 1; childNamed(parent, name); ++k) name = restoredName(origName, k);
    bool taken = name != origName;

    // Re-attach, re-register paths, and put the documents back in the graphs.
    n->name = name;
    n->parent = parent;
    insertInCreationOrder(parent, n);
    registerPaths(n);
    DynArray<Doc*> docs;
    collectDocs(n, docs);
    for (int i = 0; i < docs.size(); ++i) docs[i]->binned = false;
    for (int i = 0; i < docs.size(); ++i) graphAddDoc(docs[i]);
    if (!embedGraphAcyclic(nullptr)) {
        // Undo: the restored documents would close an embed cycle.
        for (int i = docs.size() - 1; i >= 0; --i) graphRemoveDoc(docs[i]);
        for (int i = 0; i < docs.size(); ++i) docs[i]->binned = true;
        unregisterPaths(n);
        for (int i = 0; i < parent->kids.size(); ++i) {
            if (parent->kids[i] == n) {
                parent->kids.removeAt(i);
                break;
            }
        }
        n->parent = nullptr;
        n->name = origName;
        out_ << "error: restore rejected, it would create an embed cycle\n";
        return;
    }
    bin_.removeAt(idx);
    out_ << "restored " << pathOf(n);
    if (folderGone && taken) out_ << " (its folder is not available; " << origName << " was taken)";
    else if (folderGone) out_ << " (its folder " << item.fromPath << " is not available)";
    else if (taken) out_ << " (" << origName << " was taken)";
    out_ << "\n";
}

// Frees a detached subtree: every document's tree, map, staged ops and head
// reference, then the nodes themselves.
void Engine::freeSubtree(Node* n, int& docsFreed, DynArray<unsigned long long>& freedIds) {
    for (int i = 0; i < n->kids.size(); ++i) freeSubtree(n->kids[i], docsFreed, freedIds);
    if (n->doc) {
        freedIds.push(n->doc->id);
        destroyDoc(n->doc);
        ++docsFreed;
    }
    delete n;
}

void Engine::destroyDoc(Doc* d) {
    for (int i = 0; i < d->staged.size(); ++i) delete d->staged.get(i);
    d->staged.clear();
    d->text.clear();
    Commit* h = d->head;
    d->head = nullptr;
    dropRef(h);  // may cascade up the DAG
    docsById_.remove(d->id);
    for (int i = 0; i < docs_.size(); ++i) {
        if (docs_[i] == d) {
            docs_.removeAt(i);
            break;
        }
    }
    if (cur_ == d) cur_ = nullptr;
    delete d;
}

void Engine::cmdEmptyBin() {
    int items = bin_.size();
    int docsFreed = 0;
    DynArray<unsigned long long> ids;
    for (int i = 0; i < bin_.size(); ++i) freeSubtree(bin_[i].node, docsFreed, ids);
    bin_.clear();
    if (ids.size() > 0) {
        HashSet<unsigned long long> gone;
        for (int i = 0; i < ids.size(); ++i) gone.add(ids[i]);
        purgePostings(gone);  // one scan along the leaf links
    }
    out_ << "emptied the bin: " << plural(items, "item", "items") << " deleted permanently, "
         << plural(docsFreed, "document", "documents") << " freed\n";
}
