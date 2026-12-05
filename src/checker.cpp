// checker.cpp - invariant checker (check on|off). Runs after every command
// while on; the first broken rule is reported as
//   INVARIANT FAILED: <name>: <detail>
#include "engine.h"

// Saved text of every document, rebuilt once per check by replaying the
// first-parent chain of its head commit (documents that share a head, such as
// a fresh fork, share one replay). It never trusts the working text.
struct SavedCache {
    HashMap<unsigned long long, const DocText*> byDoc;
    HashMap<unsigned long long, const DocText*> byHead;  // CommitID -> replayed text
    DynArray<DocText*> owned;
    ~SavedCache() {
        for (int i = 0; i < owned.size(); ++i) delete owned[i];
    }
};

bool Engine::verifyAll(std::string& name, std::string& detail) {
    // ---- AVL trees and LineID maps --------------------------------------
    for (int i = 0; i < docs_.size(); ++i) {
        Doc* d = docs_[i];
        std::string why;
        if (!d->text.tree.verify(why)) {
            if (why.find("balance") != std::string::npos) name = "avl-balance";
            else if (why.find("size") != std::string::npos) name = "avl-size";
            else if (why.find("height") != std::string::npos) name = "avl-height";
            else name = "avl-parent";
            detail = d->node->name + ", " + why;
            return false;
        }
        if (d->text.map.size() != d->text.lines()) {
            name = "avl-linemap";
            detail = d->node->name + ", map has " + std::to_string(d->text.map.size()) +
                     " lines, tree has " + std::to_string(d->text.lines());
            return false;
        }
        bool ok = true;
        d->text.forEachLine([&](LineNode* n) {
            if (ok && d->text.find(n->id) != n) {
                ok = false;
                detail = d->node->name + ", L" + std::to_string(n->id) + " not in the LineID map";
            }
        });
        if (!ok) {
            name = "avl-linemap";
            return false;
        }
    }

    // ---- commit DAG -------------------------------------------------------
    HashMap<unsigned long long, int> expected;  // children + heads per commit
    bool dagOk = true;
    commits_.forEach([&](const unsigned long long& id, Commit* const& c) {
        if (!dagOk) return;
        int want = 0;
        if (c->p1) want = c->p1->depth + 1;
        if (c->p2 && c->p2->depth + 1 > want) want = c->p2->depth + 1;
        // depth strictly larger than every parent's also proves acyclicity
        if (c->depth != want) {
            dagOk = false;
            name = "dag-depth";
            detail = "c" + std::to_string(id) + " has depth " + std::to_string(c->depth) +
                     ", expected " + std::to_string(want);
            return;
        }
        Commit* parents[2] = {c->p1, c->p2};
        for (int pi = 0; pi < 2; ++pi) {
            Commit* p = parents[pi];
            if (!p) continue;
            Commit* const* q = commits_.find(p->id);
            if (!q || *q != p) {
                dagOk = false;
                name = "dag-parent";
                detail = "c" + std::to_string(id) + " points at a freed parent";
                return;
            }
            int* e = expected.find(p->id);
            if (e) ++*e;
            else expected.put(p->id, 1);
        }
    });
    if (!dagOk) return false;
    for (int i = 0; i < docs_.size(); ++i) {
        Commit* h = docs_[i]->head;
        Commit* const* q = h ? commits_.find(h->id) : nullptr;
        if (!q || *q != h) {
            name = "dag-head";
            detail = docs_[i]->node->name + " has a missing head commit";
            return false;
        }
        int* e = expected.find(h->id);
        if (e) ++*e;
        else expected.put(h->id, 1);
    }
    commits_.forEach([&](const unsigned long long& id, Commit* const& c) {
        if (!dagOk) return;
        int* e = expected.find(id);
        int want = e ? *e : 0;
        if (c->refs != want) {
            dagOk = false;
            name = "dag-refcount";
            detail = "c" + std::to_string(id) + " has " + std::to_string(c->refs) +
                     " references, expected " + std::to_string(want);
        }
    });
    if (!dagOk) return false;

    // ---- B+ tree structure --------------------------------------------------
    if (!index_.verify(detail)) {
        name = "bplus-structure";
        return false;
    }

    // Saved text of every document (live or binned).
    SavedCache saved;
    for (int i = 0; i < docs_.size(); ++i) {
        Doc* d = docs_[i];
        const DocText* const* known = saved.byHead.find(d->head->id);
        if (known) {
            saved.byDoc.put(d->id, *known);
            continue;
        }
        DocText* t = new DocText;
        savedText(d, *t);  // replay of the first-parent chain
        saved.owned.push(t);
        saved.byHead.put(d->head->id, t);
        saved.byDoc.put(d->id, t);
    }

    // ---- a document with nothing staged must equal its saved history -------
    for (int i = 0; i < docs_.size(); ++i) {
        Doc* d = docs_[i];
        if (!d->staged.empty()) continue;
        DynArray<LineNode*> work, hist;
        d->text.forEachLine([&](LineNode* n) { work.push(n); });
        (*saved.byDoc.find(d->id))->forEachLine([&](LineNode* n) { hist.push(n); });
        int bad = work.size() == hist.size() ? -1 : 0;
        for (int k = 0; k < work.size() && bad < 0; ++k) {
            if (work[k]->id != hist[k]->id || work[k]->text != hist[k]->text ||
                work[k]->author != hist[k]->author)
                bad = k;
        }
        if (bad >= 0) {
            name = "saved-text";
            detail = d->node->name + ", nothing staged but the text differs from a replay of c" +
                     std::to_string(d->head->id) + " at line " + std::to_string(bad + 1);
            return false;
        }
    }

    // ---- postings: each resolves to a saved line containing the token, in a
    // document whose head filter has the token -------------------------------
    long postings = 0;
    for (BNode* l = index_.firstLeaf(); l; l = l->next) {
        for (int i = 0; i < l->n; ++i) {
            const std::string& key = l->keys[i];
            const PostingList& pl = *l->vals[i];
            for (int j = 0; j < pl.size(); ++j) {
                ++postings;
                if (j > 0 && (pl[j - 1].file > pl[j].file ||
                              (pl[j - 1].file == pl[j].file && pl[j - 1].line >= pl[j].line))) {
                    name = "bplus-postings";
                    detail = "posting list of \"" + key + "\" is not sorted";
                    return false;
                }
                const DocText* const* tp = saved.byDoc.find(pl[j].file);
                LineNode* n = tp ? (*tp)->find(pl[j].line) : nullptr;
                DynArray<std::string> toks;
                if (n) distinctTokens(n->text, toks);
                bool has = false;
                for (int t = 0; t < toks.size() && !has; ++t) has = toks[t] == key;
                if (!has) {
                    name = "bplus-postings";
                    detail = "\"" + key + "\" -> (F" + std::to_string(pl[j].file) + ",L" +
                             std::to_string(pl[j].line) + ") is not a saved line with that token";
                    return false;
                }
                if (!(*docsById_.find(pl[j].file))->head->bloom.test(key)) {
                    name = "bplus-postings";
                    detail = "head filter of F" + std::to_string(pl[j].file) + " lacks \"" + key + "\"";
                    return false;
                }
            }
        }
    }

    // ---- completeness of the index and no Bloom false negatives -----------
    long wanted = 0;
    for (int i = 0; i < docs_.size(); ++i) {
        Doc* d = docs_[i];
        const DocText* t = *saved.byDoc.find(d->id);
        bool ok = true;
        t->forEachLine([&](LineNode* n) {
            if (!ok) return;
            DynArray<std::string> toks;
            distinctTokens(n->text, toks);
            wanted += toks.size();
            for (int k = 0; k < toks.size() && ok; ++k) {
                if (!d->head->bloom.test(toks[k])) {
                    ok = false;
                    name = "bloom-false-negative";
                    detail = d->node->name + ", head c" + std::to_string(d->head->id) + " rejects \"" +
                             toks[k] + "\"";
                } else if (!index_.lookup(toks[k]) ||
                           !BPlusTree::hasPosting(*index_.lookup(toks[k]), d->id, n->id)) {
                    ok = false;
                    name = "bplus-postings";
                    detail = "missing posting \"" + toks[k] + "\" -> (F" + std::to_string(d->id) + ",L" +
                             std::to_string(n->id) + ")";
                }
            }
        });
        if (!ok) return false;
    }
    if (wanted != postings) {
        name = "bplus-postings";
        detail = std::to_string(postings) + " postings, saved text needs " + std::to_string(wanted);
        return false;
    }

    // ---- link and embed graphs equal a rebuild from saved text -------------
    for (int i = 0; i < docs_.size(); ++i) {
        Doc* d = docs_[i];
        for (int k = 0; k < 2; ++k) {
            const char* gname = k == G_LINK ? "link-graph" : "embed-graph";
            GraphLists& g = d->g[k];
            if (d->binned) {
                if (!g.out.empty() || !g.in.empty() || !g.unres.empty()) {
                    name = gname;
                    detail = d->node->name + " is in the bin but still has edges";
                    return false;
                }
                continue;
            }
            HashMap<std::string, int> want, have;
            const DocText* t = *saved.byDoc.find(d->id);
            t->forEachLine([&](LineNode* n) {
                DynArray<std::string> ps;
                refsOf(d, n->text, k, ps);
                for (int p = 0; p < ps.size(); ++p) {
                    int* c = want.find(ps[p]);
                    if (c) ++*c;
                    else want.put(ps[p], 1);
                }
            });
            for (int e = 0; e < g.out.size(); ++e) {
                Doc* const* xp = docsById_.find(g.out[e].other);
                if (!xp || (*xp)->binned || g.out[e].count <= 0) {
                    name = gname;
                    detail = d->node->name + " has an edge to a missing or binned document";
                    return false;
                }
                int in = -1;
                const DynArray<Edge>& xin = (*xp)->g[k].in;
                for (int z = 0; z < xin.size(); ++z)
                    if (xin[z].other == d->id) in = z;
                if (in < 0 || xin[in].count != g.out[e].count) {
                    name = gname;
                    detail = "edge " + d->node->name + " -> " + (*xp)->node->name +
                             " is missing from the incoming list";
                    return false;
                }
                have.put(pathOf((*xp)->node), g.out[e].count);
            }
            for (int e = 0; e < g.in.size(); ++e) {
                Doc* const* yp = docsById_.find(g.in[e].other);
                bool found = false;
                if (yp)
                    for (int z = 0; z < (*yp)->g[k].out.size(); ++z)
                        found = found || (*yp)->g[k].out[z].other == d->id;
                if (!found) {
                    name = gname;
                    detail = d->node->name + " has a stale incoming edge";
                    return false;
                }
            }
            for (int u = 0; u < g.unres.size(); ++u) {
                if (liveDocAt(g.unres[u].path)) {
                    name = gname;
                    detail = d->node->name + " keeps " + g.unres[u].path + " unresolved but it exists";
                    return false;
                }
                int* c = have.find(g.unres[u].path);
                if (c) *c += g.unres[u].count;
                else have.put(g.unres[u].path, g.unres[u].count);
            }
            bool same = want.size() == have.size();
            want.forEach([&](const std::string& p, const int& c) {
                const int* h = have.find(p);
                if (!h || *h != c) same = false;
            });
            if (!same) {
                name = gname;
                detail = d->node->name + " differs from a rebuild of its saved text";
                return false;
            }
        }
    }
    std::string cyc;
    if (!embedGraphAcyclic(&cyc)) {
        name = "embed-cycle";
        detail = cyc;
        return false;
    }

    // ---- blocklist -----------------------------------------------------------
    bool blockOk = true;
    blocked_.forEach([&](const std::string& w, const char&) {
        if (blockOk && !blockFilter_.test(w)) {
            blockOk = false;
            name = "blocklist";
            detail = "\"" + w + "\" has a zero counter";
        }
    });
    if (!blockOk) return false;
    for (unsigned long long i = 0; i < blockFilter_.size(); ++i) {
        if (blockFilter_.counter(i) > 15) {
            name = "blocklist";
            detail = "counter " + std::to_string(i) + " is above 15";
            return false;
        }
    }
    return true;
}
