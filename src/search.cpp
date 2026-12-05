// search.cpp - keeping the B+ tree index current, commit Bloom filters, the
// search command, the blocklist (counting Bloom filter), the similarity
// checker and the false-positive experiment.
#include "engine.h"
#include <cmath>
#include <iomanip>

// ---------------------------------------------------------------------------
// Index upkeep (follows saved text)
// ---------------------------------------------------------------------------
static bool contains(const DynArray<std::string>& a, const std::string& s) {
    for (int i = 0; i < a.size(); ++i)
        if (a[i] == s) return true;
    return false;
}

// InsertLine adds (F, L) to every distinct token; DeleteLine removes it;
// EditLine only touches tokens that differ between old and new text.
void Engine::indexOp(const Doc* d, const Op& op) {
    DynArray<std::string> oldT, newT;
    if (op.type != OP_INSERT) distinctTokens(op.oldText, oldT);
    if (op.type != OP_DELETE) distinctTokens(op.newText, newT);
    for (int i = 0; i < oldT.size(); ++i)
        if (!contains(newT, oldT[i])) index_.removePosting(oldT[i], d->id, op.line);
    for (int i = 0; i < newT.size(); ++i)
        if (!contains(oldT, newT[i])) index_.addPosting(newT[i], d->id, op.line);
}

// Inserted text and the new text of edits set bits; nothing ever clears one,
// so deletions and edits can only cause false positives.
void Engine::addTokensToBloom(BloomFilter& f, const Op& op) {
    if (op.type == OP_DELETE) return;
    DynArray<std::string> toks;
    tokenize(op.newText, toks);
    for (int i = 0; i < toks.size(); ++i) f.add(toks[i]);
}

void Engine::copyPostings(unsigned long long from, unsigned long long to) {
    // Collect first, then insert, so the scan never sees its own additions.
    DynArray<std::string> keys;
    DynArray<unsigned long long> lines;
    for (BNode* l = index_.firstLeaf(); l; l = l->next) {
        for (int i = 0; i < l->n; ++i) {
            const PostingList& pl = *l->vals[i];
            for (int j = 0; j < pl.size(); ++j) {
                if (pl[j].file == from) {
                    keys.push(l->keys[i]);
                    lines.push(pl[j].line);
                }
            }
        }
    }
    for (int i = 0; i < keys.size(); ++i) index_.addPosting(keys[i], to, lines[i]);
}

// Removes every posting of the given documents with one scan along the leaf
// links; keys left with no postings are then deleted from the tree.
void Engine::purgePostings(const HashSet<unsigned long long>& files) {
    DynArray<std::string> emptyKeys;
    for (BNode* l = index_.firstLeaf(); l; l = l->next) {
        for (int i = 0; i < l->n; ++i) {
            PostingList& pl = *l->vals[i];
            DynArray<Posting> keep;
            for (int j = 0; j < pl.size(); ++j)
                if (!files.contains(pl[j].file)) keep.push(pl[j]);
            if (keep.size() != pl.size()) pl = keep;
            if (pl.empty()) emptyKeys.push(l->keys[i]);
        }
    }
    for (int i = 0; i < emptyKeys.size(); ++i) index_.deleteKey(emptyKeys[i]);
}

// ---------------------------------------------------------------------------
// search <word> | search <prefix>*
// ---------------------------------------------------------------------------
static bool alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

void Engine::cmdSearch(const std::string& term) {
    bool prefix = !term.empty() && term[term.size() - 1] == '*';
    std::string word = prefix ? term.substr(0, term.size() - 1) : term;
    bool ok = !word.empty();
    for (char c : word) ok = ok && alnum(c);
    if (!ok) {
        out_ << "error: search takes one word or a prefix ending in *\n";
        return;
    }
    word = lower(word);

    DynArray<Posting> hits;
    HashSet<unsigned long long> passed;
    int liveDocs = 0;
    if (!prefix) {
        // (1) Bloom filters of the head commits first.
        for (int i = 0; i < docs_.size(); ++i) {
            if (docs_[i]->binned) continue;
            ++liveDocs;
            if (docs_[i]->head->bloom.test(word)) passed.add(docs_[i]->id);
        }
        if (passed.size() == 0) {
            out_ << "no matches\n";
            return;
        }
        // (2) Then the B+ tree, keeping only documents that passed.
        const PostingList* pl = index_.lookup(word);
        if (pl)
            for (int i = 0; i < pl->size(); ++i)
                if (passed.contains((*pl)[i].file)) hits.push((*pl)[i]);
    } else {
        // Range scan along the leaf links from the first key >= prefix.
        BNode* leaf;
        int idx;
        index_.lowerBound(word, leaf, idx);
        while (leaf) {
            if (idx >= leaf->n) {
                leaf = leaf->next;
                idx = 0;
                continue;
            }
            const std::string& k = leaf->keys[idx];
            if (k.compare(0, word.size(), word) != 0) break;  // no longer starts with it
            const PostingList& pl = *leaf->vals[idx];
            for (int j = 0; j < pl.size(); ++j) hits.push(pl[j]);
            ++idx;
        }
        stableSort(hits, [](const Posting& a, const Posting& b) {
            return a.file < b.file || (a.file == b.file && a.line < b.line);
        });
        DynArray<Posting> uniq;  // merged lists, duplicates removed
        for (int i = 0; i < hits.size(); ++i)
            if (uniq.empty() || uniq.back().file != hits[i].file || uniq.back().line != hits[i].line)
                uniq.push(hits[i]);
        hits.swapWith(uniq);
    }
    // (3) Print with the current line number; skip binned documents and lines
    // missing from the working tree.
    int matches = 0, docsHit = 0;
    unsigned long long lastFile = 0;
    for (int i = 0; i < hits.size(); ++i) {
        Doc* const* dp = docsById_.find(hits[i].file);
        if (!dp || (*dp)->binned) continue;
        LineNode* n = (*dp)->text.find(hits[i].line);
        if (!n) continue;
        out_ << displayName(*dp) << ":" << (*dp)->text.tree.rank(n) << " [" << n->author << "] "
             << n->text << "\n";
        ++matches;
        if (hits[i].file != lastFile) {
            ++docsHit;
            lastFile = hits[i].file;
        }
    }
    if (matches == 0) {
        out_ << "no matches\n";
        return;
    }
    out_ << plural(matches, "match", "matches") << " in " << plural(docsHit, "document", "documents");
    if (prefix) out_ << " (bloom: skipped for prefix queries)\n";
    else out_ << " (bloom: " << passed.size() << " of " << liveDocs << " documents passed)\n";
}

// ---------------------------------------------------------------------------
// Blocklist
// ---------------------------------------------------------------------------
// A zero counter proves the token is not blocked without touching the exact
// set (an avoided lookup); otherwise the exact set decides.
bool Engine::checkToken(const std::string& tok) {
    if (!blockFilter_.test(tok)) {
        ++avoided_;
        return false;
    }
    return blocked_.contains(tok);
}

bool Engine::isBlockedQuiet(const std::string& tok) const { return blocked_.contains(tok); }

void Engine::cmdBlock(const std::string& raw, bool on) {
    bool ok = !raw.empty();
    for (char c : raw) ok = ok && alnum(c);
    if (!ok) {
        out_ << "error: a blocked word may contain only letters and digits\n";
        return;
    }
    std::string w = lower(raw);
    if (on) {
        if (blocked_.contains(w)) {
            out_ << "error: " << w << " is already blocked\n";
            return;
        }
        blocked_.add(w);
        blockFilter_.add(w);
        out_ << "blocked " << w << "\n";
    } else {
        if (!blocked_.contains(w)) {
            out_ << "error: " << w << " is not blocked\n";
            return;
        }
        blocked_.remove(w);
        blockFilter_.remove(w);
        out_ << "unblocked " << w << "\n";
    }
}

void Engine::cmdBlocked() {
    DynArray<std::string> words;
    blocked_.forEach([&](const std::string& k, const char&) { words.push(k); });
    stableSort(words, [](const std::string& a, const std::string& b) { return a < b; });
    for (int i = 0; i < words.size(); ++i) out_ << words[i] << "\n";
    out_ << "exact lookups avoided: " << avoided_ << "\n";
}

// ---------------------------------------------------------------------------
// similar <k> [percent]
// ---------------------------------------------------------------------------
struct SimDoc {
    Doc* doc;
    DynArray<std::string> shingles;  // distinct
    HashSet<std::string>* exact;
    BloomFilter* bloom;
};

struct SimPair {
    long long num, den;   // Bloom estimate as a fraction
    long long enm, eden;  // exact value as a fraction
    int visit;
    int a, b;
};

// a/b < c/d without floating point
static bool fracLess(long long a, long long b, long long c, long long d) { return a * d < c * b; }

// Rounded to a whole percent, halves up.
static long long pct(long long num, long long den) { return (200 * num + den) / (2 * den); }

void Engine::cmdSimilar(const DynArray<std::string>& w) {
    unsigned long long kArg = 0, pArg = 80;
    // k may be any positive number (at most 1,225 pairs exist, so larger k just
    // means "all"); the threshold is a percentage from 0 to 100.
    if (!parseNumber(w[1], kArg) || kArg < 1 || (w.size() == 3 && (!parseNumber(w[2], pArg) || pArg > 100))) {
        usage("similar <k> [percent]");
        return;
    }
    long k = kArg > 100000 ? 100000 : (long)kArg, threshold = (long)pArg;
    // Shingles of every live document with at least 3 tokens (working text).
    DynArray<SimDoc> docs;
    for (int i = 0; i < docs_.size(); ++i) {
        Doc* d = docs_[i];
        if (d->binned) continue;
        DynArray<std::string> toks;
        d->text.forEachLine([&](LineNode* n) { tokenize(n->text, toks); });
        if (toks.size() < SHINGLE_W) continue;
        SimDoc sd;
        sd.doc = d;
        sd.exact = new HashSet<std::string>;
        for (int t = 0; t + SHINGLE_W <= toks.size(); ++t) {
            std::string sh = toks[t] + " " + toks[t + 1] + " " + toks[t + 2];
            if (!sd.exact->contains(sh)) {
                sd.exact->add(sh);
                sd.shingles.push(sh);
            }
        }
        sd.bloom = new BloomFilter((unsigned long long)sd.shingles.size() * 10, SIM_K);  // m = 10n, k = 7
        for (int t = 0; t < sd.shingles.size(); ++t) sd.bloom->add(sd.shingles[t]);
        docs.push(sd);
    }
    // Min-heap keyed by the Bloom estimate; on equal scores the later visit
    // counts as smaller, so ties report in visit order.
    auto less = [](const SimPair& x, const SimPair& y) {
        if (fracLess(x.num, x.den, y.num, y.den)) return true;
        if (fracLess(y.num, y.den, x.num, x.den)) return false;
        return x.visit > y.visit;
    };
    BoundedMinHeap<SimPair, decltype(less)> heap((int)k, less);
    int visit = 0;
    for (int i = 0; i < docs.size(); ++i) {
        for (int j = i + 1; j < docs.size(); ++j) {
            SimDoc& A = docs[i];
            SimDoc& B = docs[j];
            long long aInB = 0, aInBx = 0, bInA = 0, bInAx = 0;
            for (int s = 0; s < A.shingles.size(); ++s) {
                if (B.bloom->test(A.shingles[s])) ++aInB;
                if (B.exact->contains(A.shingles[s])) ++aInBx;
            }
            for (int s = 0; s < B.shingles.size(); ++s) {
                if (A.bloom->test(B.shingles[s])) ++bInA;
                if (A.exact->contains(B.shingles[s])) ++bInAx;
            }
            long long nA = A.shingles.size(), nB = B.shingles.size();
            SimPair p;
            p.visit = ++visit;
            p.a = i;
            p.b = j;
            // score = the larger of the two containment directions
            if (fracLess(aInB, nA, bInA, nB)) { p.num = bInA; p.den = nB; }
            else { p.num = aInB; p.den = nA; }
            if (fracLess(aInBx, nA, bInAx, nB)) { p.enm = bInAx; p.eden = nB; }
            else { p.enm = aInBx; p.eden = nA; }
            if (p.num * 100 >= threshold * p.den) heap.offer(p);
        }
    }
    if (heap.size() == 0) {
        out_ << "no pairs at or above " << threshold << "%\n";
    } else {
        DynArray<SimPair> asc;
        while (heap.size() > 0) asc.push(heap.popMin());
        auto col = [](const std::string& s, int wdt) {
            std::string r = s;
            while ((int)r.size() < wdt) r += ' ';
            return r;
        };
        auto rcol = [](const std::string& s, int wdt) {
            std::string r = s;
            while ((int)r.size() < wdt) r = " " + r;
            return r;
        };
        out_ << col("rank", 6) << col("A", 18) << col("B", 18) << rcol("bloom", 6) << rcol("exact", 8)
             << "   note\n";
        int rank = 0;
        for (int i = asc.size() - 1; i >= 0; --i) {
            const SimPair& p = asc[i];
            Doc* a = docs[p.a].doc;
            Doc* b = docs[p.b].doc;
            Commit* base = lca(a->head, b->head, nullptr, nullptr);
            out_ << col(std::to_string(++rank), 6) << col(displayName(a), 18) << col(displayName(b), 18)
                 << rcol(std::to_string(pct(p.num, p.den)) + "%", 6)
                 << rcol(std::to_string(pct(p.enm, p.eden)) + "%", 8);
            if (base) out_ << "   fork-related (LCA c" << base->id << ")";
            out_ << "\n";
        }
    }
    for (int i = 0; i < docs.size(); ++i) {
        delete docs[i].exact;
        delete docs[i].bloom;
    }
}

// ---------------------------------------------------------------------------
// fptest <bloom|counting> <m> <k> <n>
// Adds w0..w(n-1), queries x0..x9999 (never added) and compares the measured
// false-positive rate with (1 - e^(-kn/m))^k.
// ---------------------------------------------------------------------------
void Engine::cmdFptest(const DynArray<std::string>& w) {
    const char* syn = "fptest <bloom|counting> <m> <k> <n>";
    unsigned long long v[3];
    for (int i = 0; i < 3; ++i) {
        if (!parseNumber(w[i + 2], v[i]) || v[i] < 1) {
            usage(syn);
            return;
        }
    }
    if (w[1] != "bloom" && w[1] != "counting") {
        usage(syn);
        return;
    }
    // Practical limits so one command cannot exhaust memory or run for hours.
    // They are stated in README.md and REPORT.md, and named in the message.
    if (v[0] > FPTEST_MAX_M || v[1] > FPTEST_MAX_K || v[2] > FPTEST_MAX_N) {
        out_ << "error: fptest supports m up to " << FPTEST_MAX_M << ", k up to " << FPTEST_MAX_K
             << " and n up to " << FPTEST_MAX_N << "\n";
        return;
    }
    long m = (long)v[0], k = (long)v[1], n = (long)v[2];
    const int QUERIES = 10000;
    int positives = 0, saturated = 0;
    if (w[1] == "bloom") {
        BloomFilter f((unsigned long long)m, (int)k);
        for (long i = 0; i < n; ++i) f.add("w" + std::to_string(i));
        for (int i = 0; i < QUERIES; ++i)
            if (f.test("x" + std::to_string(i))) ++positives;
    } else {
        CountingBloom f((unsigned long long)m, (int)k);
        for (long i = 0; i < n; ++i) f.add("w" + std::to_string(i));
        for (int i = 0; i < QUERIES; ++i)
            if (f.test("x" + std::to_string(i))) ++positives;
        saturated = f.saturated();
    }
    double formula = std::pow(1.0 - std::exp(-(double)k * (double)n / (double)m), (double)k) * 100.0;
    double measured = positives * 100.0 / QUERIES;
    std::ios::fmtflags saved = out_.flags();
    std::streamsize prec = out_.precision();
    out_ << std::fixed << std::setprecision(2);
    out_ << "fptest " << w[1] << " m=" << m << " k=" << k << " n=" << n << "\n";
    out_ << "formula : " << formula << "%    (1 - e^(-kn/m))^k\n";
    out_ << "measured : " << measured << "%   (" << positives << " of " << QUERIES
         << " queries answered \"probably present\")\n";
    if (w[1] == "counting") out_ << "saturated counters: " << saturated << "\n";
    out_.flags(saved);
    out_.precision(prec);
}
