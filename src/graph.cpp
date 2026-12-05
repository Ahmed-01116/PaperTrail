// graph.cpp - link graph ([[name]]) and embed graph ({{embed:name}}).
// Each document holds, per graph, an outgoing and an incoming adjacency list
// of (FileID, count) edges plus a list of unresolved targets. Both graphs
// follow saved text and are updated incrementally from saved ops.
#include "engine.h"

// ---------------------------------------------------------------------------
// Parsing
// ---------------------------------------------------------------------------
static bool validTarget(const std::string& s, bool (*validName)(const std::string&)) {
    if (s.empty()) return false;
    if (s[0] != '/') return validName(s);
    // Absolute path: /seg/seg/... with every segment a valid name.
    std::string seg;
    int segs = 0;
    for (size_t i = 1; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == '/') {
            if (!validName(seg)) return false;
            ++segs;
            seg.clear();
        } else {
            seg += s[i];
        }
    }
    return segs > 0;
}

// Finds [[target]] (links) or {{embed:target}} (embeds) in a line.
void Engine::extractRefs(const std::string& text, int kind, DynArray<std::string>& raw) {
    const std::string open = kind == G_LINK ? "[[" : "{{embed:";
    const std::string close = kind == G_LINK ? "]]" : "}}";
    size_t i = 0;
    while (true) {
        size_t s = text.find(open, i);
        if (s == std::string::npos) return;
        size_t e = text.find(close, s + open.size());
        if (e == std::string::npos) return;
        std::string target = text.substr(s + open.size(), e - s - open.size());
        if (validTarget(target, &Engine::validName)) {
            raw.push(target);
            i = e + close.size();
        } else {
            i = s + 1;  // not a link: keep scanning just after this bracket
        }
    }
}

// A plain name means "in the same folder as the document"; an absolute path
// is used as written.
std::string Engine::resolveRef(const Node* folder, const std::string& raw) const {
    if (!raw.empty() && raw[0] == '/') return raw;
    std::string base = pathOf(folder);
    return base == "/" ? "/" + raw : base + "/" + raw;
}

void Engine::refsOf(const Doc* d, const std::string& text, int kind,
                    DynArray<std::string>& paths) const {
    DynArray<std::string> raw;
    extractRefs(text, kind, raw);
    for (int i = 0; i < raw.size(); ++i) paths.push(resolveRef(d->node->parent, raw[i]));
}

// ---------------------------------------------------------------------------
// Edge and unresolved-list maintenance
// ---------------------------------------------------------------------------
static int findEdge(const DynArray<Edge>& list, unsigned long long other) {
    for (int i = 0; i < list.size(); ++i)
        if (list[i].other == other) return i;
    return -1;
}

void Engine::incEdge(Doc* from, Doc* to, int k, int by) {
    int o = findEdge(from->g[k].out, to->id);
    if (o >= 0) {
        from->g[k].out[o].count += by;
        int in = findEdge(to->g[k].in, from->id);
        if (in >= 0) to->g[k].in[in].count += by;
        return;
    }
    Edge e;
    e.other = to->id;
    e.count = by;
    from->g[k].out.push(e);  // edges stay in the order they were first created
    e.other = from->id;
    to->g[k].in.push(e);
}

void Engine::decEdge(Doc* from, Doc* to, int k, int by) {
    int o = findEdge(from->g[k].out, to->id);
    if (o < 0) return;
    int in = findEdge(to->g[k].in, from->id);
    from->g[k].out[o].count -= by;
    if (in >= 0) to->g[k].in[in].count -= by;
    if (from->g[k].out[o].count <= 0) {  // count reached 0: remove the edge
        from->g[k].out.removeAt(o);
        if (in >= 0) to->g[k].in.removeAt(in);
    }
}

static void addUnres(DynArray<Unres>& list, const std::string& path, int by) {
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].path == path) {
            list[i].count += by;
            return;
        }
    }
    Unres u;
    u.path = path;
    u.count = by;
    list.push(u);
}

void Engine::incRef(Doc* d, int k, const std::string& path, int by) {
    Doc* t = liveDocAt(path);  // resolved through the path table when saved
    if (t) incEdge(d, t, k, by);
    else addUnres(d->g[k].unres, path, by);
}

void Engine::decRef(Doc* d, int k, const std::string& path, int by) {
    Doc* t = liveDocAt(path);
    if (t) {
        decEdge(d, t, k, by);
        return;
    }
    DynArray<Unres>& list = d->g[k].unres;
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].path != path) continue;
        list[i].count -= by;
        if (list[i].count <= 0) list.removeAt(i);
        return;
    }
}

// Net change per target for one op: references in the old text count -1,
// in the new text +1; unchanged references cancel out.
void Engine::opDeltas(const Doc* d, const Op& op, int k, DynArray<RefDelta>& out) const {
    DynArray<std::string> oldP, newP;
    if (op.type != OP_INSERT) refsOf(d, op.oldText, k, oldP);
    if (op.type != OP_DELETE) refsOf(d, op.newText, k, newP);
    DynArray<RefDelta> acc;
    auto bump = [&acc](const std::string& p, int v) {
        for (int i = 0; i < acc.size(); ++i) {
            if (acc[i].path == p) {
                acc[i].delta += v;
                return;
            }
        }
        RefDelta r;
        r.path = p;
        r.delta = v;
        acc.push(r);
    };
    for (int i = 0; i < oldP.size(); ++i) bump(oldP[i], -1);
    for (int i = 0; i < newP.size(); ++i) bump(newP[i], +1);
    for (int i = 0; i < acc.size(); ++i)
        if (acc[i].delta != 0) out.push(acc[i]);
}

void Engine::applyLinkOps(Doc* d, Op* const* ops, int n) {
    for (int i = 0; i < n; ++i) {
        DynArray<RefDelta> ds;
        opDeltas(d, *ops[i], G_LINK, ds);
        for (int j = 0; j < ds.size(); ++j) {
            if (ds[j].delta > 0) incRef(d, G_LINK, ds[j].path, ds[j].delta);
            else decRef(d, G_LINK, ds[j].path, -ds[j].delta);
        }
    }
}

// Embed edges are added one at a time, tentatively; a new edge u -> v is
// checked with wouldCreateCycle first. On a cycle every change made so far
// is rolled back and false is returned.
bool Engine::applyEmbedOps(Doc* d, Op* const* ops, int n, DynArray<RefDelta>& log,
                           std::string& cyclePath) {
    for (int i = 0; i < n; ++i) {
        DynArray<RefDelta> ds;
        opDeltas(d, *ops[i], G_EMBED, ds);
        for (int j = 0; j < ds.size(); ++j) {
            if (ds[j].delta > 0) {
                Doc* t = liveDocAt(ds[j].path);
                if (t && findEdge(d->g[G_EMBED].out, t->id) < 0 && wouldCreateCycle(d, t, cyclePath)) {
                    rollbackEmbed(d, log);
                    return false;
                }
                incRef(d, G_EMBED, ds[j].path, ds[j].delta);
            } else {
                decRef(d, G_EMBED, ds[j].path, -ds[j].delta);
            }
            log.push(ds[j]);
        }
    }
    return true;
}

void Engine::rollbackEmbed(Doc* d, DynArray<RefDelta>& log) {
    for (int i = log.size() - 1; i >= 0; --i) {
        if (log[i].delta > 0) decRef(d, G_EMBED, log[i].path, log[i].delta);
        else incRef(d, G_EMBED, log[i].path, -log[i].delta);
    }
    log.clear();
}

// rm: the document leaves both graphs. Its outgoing edges disappear from its
// neighbours' incoming lists, and links that pointed at it become unresolved.
void Engine::graphRemoveDoc(Doc* d) {
    std::string path = pathOf(d->node);
    for (int k = 0; k < 2; ++k) {
        int gk = k;
        for (int i = 0; i < d->g[k].in.size(); ++i) {
            Edge e = d->g[k].in[i];
            if (e.other == d->id) continue;
            Doc* const* yp = docsById_.find(e.other);
            if (!yp) continue;
            Doc* y = *yp;
            int o = findEdge(y->g[k].out, d->id);
            if (o >= 0) y->g[k].out.removeAt(o);
            addUnres(y->g[k].unres, path, e.count);
        }
        for (int i = 0; i < d->g[k].out.size(); ++i) {
            Edge e = d->g[k].out[i];
            if (e.other == d->id) continue;
            Doc* const* xp = docsById_.find(e.other);
            if (!xp) continue;
            int in = findEdge((*xp)->g[k].in, d->id);
            if (in >= 0) (*xp)->g[k].in.removeAt(in);
        }
        d->g[k].out.clear();
        d->g[k].in.clear();
        d->g[k].unres.clear();
        (void)gk;
    }
}

// Unresolved entries naming d's path become edges.
void Engine::resolveUnresolvedFor(Doc* d) {
    std::string path = pathOf(d->node);
    for (int i = 0; i < docs_.size(); ++i) {  // at most 50 documents
        Doc* y = docs_[i];
        if (y->binned) continue;
        for (int k = 0; k < 2; ++k) {
            DynArray<Unres>& list = y->g[k].unres;
            for (int j = 0; j < list.size(); ++j) {
                if (list[j].path != path) continue;
                int c = list[j].count;
                list.removeAt(j);
                incEdge(y, d, k, c);
                break;
            }
        }
    }
}

// restore / fork: rescan the (saved) text, then pick up waiting links.
void Engine::graphAddDoc(Doc* d) {
    d->text.forEachLine([&](LineNode* n) {
        for (int k = 0; k < 2; ++k) {
            DynArray<std::string> paths;
            refsOf(d, n->text, k, paths);
            for (int i = 0; i < paths.size(); ++i) incRef(d, k, paths[i], 1);
        }
    });
    resolveUnresolvedFor(d);
}

// ---------------------------------------------------------------------------
// Embed cycle detection: iterative DFS with an explicit stack
// ---------------------------------------------------------------------------
// Would the embed u -> v close a cycle, i.e. can v already reach u?
bool Engine::wouldCreateCycle(Doc* u, Doc* v, std::string& cyclePath) {
    if (u == v) {
        cyclePath = displayName(u) + " -> " + displayName(u);
        return true;
    }
    HashMap<unsigned long long, unsigned long long> parent;  // visited set + DFS tree for the path
    Stack<Doc*> st;
    st.push(v);
    parent.put(v->id, 0);
    while (!st.empty()) {
        Doc* x = st.pop();
        if (x == u) {
            // Rebuild v -> ... -> u, then close it with -> v.
            DynArray<Doc*> chain;
            for (unsigned long long id = u->id; id != 0; id = *parent.find(id)) chain.push(*docsById_.find(id));
            cyclePath.clear();
            for (int i = chain.size() - 1; i >= 0; --i) cyclePath += displayName(chain[i]) + " -> ";
            cyclePath += displayName(v);
            return true;
        }
        const DynArray<Edge>& out = x->g[G_EMBED].out;
        for (int i = out.size() - 1; i >= 0; --i) {  // reversed so edge order is explored first
            if (parent.contains(out[i].other)) continue;
            Doc* const* np = docsById_.find(out[i].other);
            if (!np) continue;
            parent.put(out[i].other, x->id);
            st.push(*np);
        }
    }
    return false;
}

// Whole-graph cycle check (three colours, explicit stack).
bool Engine::embedGraphAcyclic(std::string* cyclePath) {
    HashMap<unsigned long long, int> colour;  // 1 = on the stack, 2 = finished
    for (int s = 0; s < docs_.size(); ++s) {
        Doc* start = docs_[s];
        if (start->binned || colour.contains(start->id)) continue;
        Stack<Doc*> nodes;
        Stack<int> next;
        nodes.push(start);
        next.push(0);
        colour.put(start->id, 1);
        while (!nodes.empty()) {
            Doc* x = nodes.top();
            int& i = next.top();
            const DynArray<Edge>& out = x->g[G_EMBED].out;
            if (i < out.size()) {
                unsigned long long y = out[i++].other;
                int* c = colour.find(y);
                if (c && *c == 1) {
                    if (cyclePath) *cyclePath = "through " + displayName(x);
                    return false;
                }
                if (!c) {
                    Doc* const* yp = docsById_.find(y);
                    if (!yp) continue;
                    colour.put(y, 1);
                    nodes.push(*yp);
                    next.push(0);
                }
            } else {
                colour.put(x->id, 2);
                nodes.pop();
                next.pop();
            }
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------
void Engine::cmdBacklinks() {
    if (!needDoc()) return;
    const DynArray<Edge>& in = cur_->g[G_LINK].in;  // O(number of backlinks)
    for (int i = 0; i < in.size(); ++i) out_ << displayName(*docsById_.find(in[i].other)) << "\n";
}

// Breadth-first search along outgoing links with the ring queue.
void Engine::cmdRelated(const std::string& arg) {
    unsigned long long h = 0;  // any number of hops; more than 50 just means "all"
    if (!parseNumber(arg, h)) {
        usage("related <h>");
        return;
    }
    if (!needDoc()) return;
    HashMap<unsigned long long, long> dist;
    RingQueue<Doc*> q;
    dist.put(cur_->id, 0);
    q.push(cur_);
    while (!q.empty()) {
        Doc* x = q.pop();
        long dx = *dist.find(x->id);
        if ((unsigned long long)dx >= h) continue;
        const DynArray<Edge>& out = x->g[G_LINK].out;
        for (int i = 0; i < out.size(); ++i) {
            if (dist.contains(out[i].other)) continue;
            Doc* y = *docsById_.find(out[i].other);
            dist.put(y->id, dx + 1);
            out_ << dx + 1 << " " << displayName(y) << "\n";
            q.push(y);
        }
    }
}

void Engine::cmdBroken() {
    for (int i = 0; i < docs_.size(); ++i) {
        Doc* d = docs_[i];
        if (d->binned) continue;
        for (int k = 0; k < 2; ++k) {
            const DynArray<Unres>& list = d->g[k].unres;
            for (int j = 0; j < list.size(); ++j)
                out_ << displayName(d) << " -> " << displayPath(list[j].path)
                     << (k == G_LINK ? " (link)" : " (embed)") << "\n";
        }
    }
}

void Engine::cmdOrphans() {
    for (int i = 0; i < docs_.size(); ++i) {
        Doc* d = docs_[i];
        if (!d->binned && d->g[G_LINK].in.empty()) out_ << displayName(d) << "\n";
    }
}

// as <author> embed <name>: dry-run cycle check, then stage the embed line.
void Engine::cmdEmbed(const std::string& author, const std::string& target) {
    Doc* t = resolveDoc(target);
    if (!t) return;
    std::string cycle;
    if (wouldCreateCycle(cur_, t, cycle)) {
        out_ << "error: embed rejected, it would create a cycle\n  " << cycle << "\n";
        return;
    }
    DocText& txt = cur_->text;
    if (txt.lines() >= MAX_LINES) {
        out_ << "error: limit of " << MAX_LINES << " lines per document reached\n";
        return;
    }
    std::string ref = t->node->parent == cur_->node->parent ? t->node->name : pathOf(t->node);
    std::string lineText = "{{embed:" + ref + "}}";
    if ((int)lineText.size() > MAX_TEXT) {  // same limit as add and edit
        out_ << "error: line text is longer than " << MAX_TEXT << " characters\n";
        return;
    }
    LineNode* last = txt.tree.last();
    Op* op = new Op;
    op->type = OP_INSERT;
    op->line = nextLine_++;
    op->anchor = last ? last->id : 0;
    op->newText = lineText;
    op->author = author;
    stageOp(op);
    warnBlocked(op->newText, txt.lines());
}
