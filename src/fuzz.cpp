// fuzz.cpp - seeded fuzzer: fuzz <seed> <count>.
// Starts a fresh engine (B+ tree order 3, checker on), generates count random
// but valid commands with state = (state * 1103515245 + 12345) mod 2^31,
// runs them, and writes every command (and every merge answer) to
// fuzz_<seed>.txt as it is generated. The file starts with FUZZ_HEADER, so
// `run fuzz_<seed>.txt` replays it in the same setup: a fresh engine with
// B+ tree order 3 and the checker on (see Engine::replayFuzz).
//
// "Valid" means every generated command is accepted: the generator looks at
// the engine's state first (staged changes, shared history, stars, the
// blocklist, embed cycles) and picks a command that cannot be rejected.
#include "engine.h"
#include <fstream>

// Output sink for the fuzzed engine's normal output.
class NullBuffer : public std::streambuf {
protected:
    int overflow(int c) override { return c; }
};

class Fuzzer : public LineSource {
public:
    Fuzzer(Engine& e, unsigned long long seed, std::ofstream& file)
        : e_(e), state_(seed % 2147483648ULL), file_(file), names_(0) {}

    unsigned int nextRand() {
        state_ = (state_ * 1103515245ULL + 12345ULL) % 2147483648ULL;
        return (unsigned int)state_;
    }
    int rnd(int n) { return n <= 0 ? 0 : (int)(nextRand() % (unsigned int)n); }

    // Merge answers are drawn from the generator and written to the file.
    bool next(std::string& line) override {
        line = rnd(2) ? "take" : "keep";
        file_ << line << "\n";
        file_.flush();
        return true;
    }
    bool isScript() const override { return true; }

    std::string generate();

private:
    void filesHere(DynArray<Node*>& files, DynArray<Node*>& folders) {
        for (int i = 0; i < e_.cwd_->kids.size(); ++i) {
            Node* n = e_.cwd_->kids[i];
            (n->folder ? folders : files).push(n);
        }
    }
    std::string pick(DynArray<Node*>& a) { return a[rnd(a.size())]->name; }
    Node* pickNode(DynArray<Node*>& a) { return a[rnd(a.size())]; }

    // Files of the current folder without staged changes (rm, fork and merge
    // refuse a document with staged changes).
    void cleanFiles(DynArray<Node*>& files, DynArray<Node*>& out) {
        for (int i = 0; i < files.size(); ++i)
            if (files[i]->doc->staged.empty()) out.push(files[i]);
    }

    // True if adding an embed edge from d to t would be rejected.
    bool embedRejected(Doc* d, Doc* t) {
        const DynArray<Edge>& out = d->g[G_EMBED].out;
        for (int i = 0; i < out.size(); ++i)
            if (out[i].other == t->id) return false;  // edge exists already: no new cycle
        std::string path;
        return e_.wouldCreateCycle(d, t, path);
    }

    // True if save would be rejected because a staged embed closes a cycle.
    // Only added embeds can close a cycle, and each can be checked alone:
    // edges leaving d never help another path reach d.
    bool saveRejected(Doc* d) {
        for (int i = 0; i < d->staged.size(); ++i) {
            DynArray<Engine::RefDelta> ds;
            e_.opDeltas(d, *d->staged.get(i), G_EMBED, ds);
            for (int j = 0; j < ds.size(); ++j) {
                if (ds[j].delta <= 0) continue;
                Doc* t = e_.liveDocAt(ds[j].path);
                if (t && embedRejected(d, t)) return true;
            }
        }
        return false;
    }
    std::string saveOrDiscard() { return saveRejected(e_.cur_) ? "discard" : "save"; }

    // Documents the current one can be merged with: another clean document
    // that shares history and whose embeds cannot close a cycle in the target.
    // True if replaying inc's commits onto cur could add an embed edge that
    // closes a cycle. Every InsertLine and EditLine on inc's first-parent chain
    // down to the shared history is looked at, because merge checks each
    // applied op in turn (an embed added and later removed still counts).
    // This may skip a merge that would have worked, never the other way round.
    bool mergeMayCloseCycle(Doc* inc, Doc* cur) {
        unsigned long long stamp = ++e_.stamp_;
        DynArray<Commit*> seen;
        e_.stampAncestors(cur->head, false, stamp, seen);
        for (Commit* c = inc->head; c && c->markB != stamp; c = c->p1) {
            for (int i = 0; i < c->ops.size(); ++i) {
                const Op& op = *c->ops.get(i);
                if (op.type == OP_DELETE) continue;
                DynArray<std::string> paths;
                e_.refsOf(cur, op.newText, G_EMBED, paths);  // resolved from the target's folder
                for (int p = 0; p < paths.size(); ++p) {
                    Doc* t = e_.liveDocAt(paths[p]);
                    if (t && embedRejected(cur, t)) return true;
                }
            }
        }
        return false;
    }

    // If fresh is given, partners whose head is not already an ancestor of the
    // current head (so the merge replays something) are also put there.
    void mergePartners(DynArray<Node*>& files, DynArray<Node*>& out, DynArray<Node*>* fresh = nullptr) {
        Doc* cur = e_.cur_;
        for (int i = 0; i < files.size(); ++i) {
            Doc* d = files[i]->doc;
            if (d == cur || !d->staged.empty()) continue;
            Commit* base = e_.lca(d->head, cur->head, nullptr, nullptr);
            if (!base) continue;
            if (mergeMayCloseCycle(d, cur)) continue;
            out.push(files[i]);
            if (fresh && base != d->head) fresh->push(files[i]);
        }
    }
    std::string author() {
        static const char* names[] = {"alice", "bob", "carol"};
        return names[rnd(3)];
    }
    std::string word() {
        static const char* words[] = {"alpha", "beta", "gamma", "delta", "eggs", "flour",
                                      "honey", "maple", "milk", "spam", "tea", "toast"};
        return words[rnd(12)];
    }
    std::string text(DynArray<Node*>& files) {
        int n = rnd(7);
        std::string t;
        for (int i = 0; i < n; ++i) {
            if (i) t += " ";
            int r = rnd(20);
            if (r == 0 && !files.empty()) t += "[[" + pick(files) + "]]";
            else if (r == 1) t += "[[ghost" + std::to_string(rnd(3)) + ".txt]]";
            else if (r == 2 && rnd(4) == 0 && !files.empty()) t += "{{embed:" + pick(files) + "}}";
            else t += word();
        }
        return "\"" + t + "\"";  // at most 6 short words: always within 200 characters
    }
    std::string lineEdit() {
        Doc* d = e_.cur_;
        DynArray<Node*> files, folders;
        filesHere(files, folders);
        int lines = d->text.lines();
        int r = rnd(10);
        std::string a = "as " + author() + " ";
        if (lines >= MAX_LINES) return a + "delete " + std::to_string(1 + rnd(lines));  // stay under the limit
        if (lines == 0 || r < 4) return a + "add " + text(files);
        if (r < 6) return a + "insert " + std::to_string(1 + rnd(lines + 1)) + " " + text(files);
        if (r < 8) return a + "edit " + std::to_string(1 + rnd(lines)) + " " + text(files);
        return a + "delete " + std::to_string(1 + rnd(lines));
    }

    Engine& e_;
    unsigned long long state_;
    std::ofstream& file_;
    int names_;
};

std::string Fuzzer::generate() {
    DynArray<Node*> files, folders, clean;
    filesHere(files, folders);
    cleanFiles(files, clean);
    int total = e_.docs_.size();
    int r = rnd(100);
    // Nothing to work on yet: create a document.
    if (files.empty() || (r < 6 && total < 40)) {
        if (total < 45) return "new d" + std::to_string(names_++) + ".txt";
        if (!clean.empty() && e_.bin_.empty()) return "rm " + pick(clean);
        if (files.empty() && e_.cwd_ != e_.root_) return "cd ..";
        return "emptybin";
    }
    // A document stuck with many staged ops (e.g. a rejected embed) is discarded.
    if (e_.cur_ && e_.cur_->staged.size() > 6 && rnd(2) == 0) return "discard";
    if (r < 8) {
        if (folders.size() < 3 && e_.cwd_ == e_.root_) return "mkdir s" + std::to_string(names_++);
        if (e_.cwd_ != e_.root_) return "cd ..";
        if (!folders.empty()) return "cd " + pick(folders);
    }
    if (r < 10 && e_.cwd_ != e_.root_) return "cd ..";
    if (r < 14 || !e_.cur_) return "open " + pick(files);
    if (r < 44) return lineEdit();
    if (r < 52) return saveOrDiscard();
    if (r < 54) return "discard";
    if (r < 59) {
        if (clean.empty()) return saveOrDiscard();
        if (total < 45) return "fork " + pick(clean) + " f" + std::to_string(names_++) + ".txt";
        return "rm " + pick(clean);
    }
    if (r < 61) {  // star or unstar, whichever the file's state allows
        Node* n = pickNode(files);
        return (n->doc->starred ? "unstar " : "star ") + n->name;
    }
    if (r < 70) {
        if (e_.cur_->staged.size() > 0) return saveOrDiscard();
        // Only documents that share history with the current one, so every
        // merge is accepted and conflicts actually happen.
        DynArray<Node*> partners, fresh;
        mergePartners(files, partners, &fresh);
        if (partners.empty()) return "log";
        DynArray<Node*>& from = (!fresh.empty() && rnd(5) != 0) ? fresh : partners;
        return "merge " + pick(from) + " into " + e_.cur_->node->name;
    }
    if (r < 72) {
        if (clean.empty()) return saveOrDiscard();
        return "rm " + pick(clean);
    }
    if (r < 74) {
        if (e_.bin_.empty()) return "bin";
        return "restore " + std::to_string(e_.bin_[rnd(e_.bin_.size())].number);
    }
    if (r < 75) return total > 30 ? "emptybin" : "bin";
    if (r < 77) {  // block a word that is not blocked, or unblock one that is
        std::string w = word();
        return (e_.blocked_.contains(w) ? "unblock " : "block ") + w;
    }
    if (r < 79) {  // embed a document that cannot close a cycle
        DynArray<Node*> targets;
        for (int i = 0; i < files.size(); ++i)
            if (!embedRejected(e_.cur_, files[i]->doc)) targets.push(files[i]);
        if (targets.empty() || e_.cur_->text.lines() >= MAX_LINES) return lineEdit();
        return "as " + author() + " embed " + pick(targets);
    }
    if (r < 82) return rnd(2) ? "search " + word() : "search " + word().substr(0, 1 + rnd(3)) + "*";
    if (r < 83) return "similar " + std::to_string(1 + rnd(4)) + " " + std::to_string(rnd(101));
    if (r < 84) return "ls " + std::string(rnd(2) ? "size desc" : "ext");
    if (r < 87) return "show";
    if (r < 88) return "log";
    if (r < 89) {  // common needs a shared ancestor
        DynArray<Node*> partners;
        mergePartners(files, partners);
        return "common " + e_.cur_->node->name + " " + (partners.empty() ? e_.cur_->node->name : pick(partners));
    }
    if (r < 90) return "view c" + std::to_string(e_.cur_->head->id);
    if (r < 91) return "authors";
    if (r < 92) return rnd(2) ? "backlinks" : "related " + std::to_string(rnd(4));
    if (r < 93) return rnd(2) ? "broken" : "orphans";
    if (r < 95) return "props " + pick(files);
    return lineEdit();
}

void Engine::cmdFuzz(const std::string& seedArg, const std::string& countArg) {
    // Any seed is accepted; the generator works mod 2^31, so the seed is
    // reduced mod 2^31 when the generator starts.
    unsigned long long seed, count;
    if (!parseNumber(seedArg, seed) || !parseNumber(countArg, count)) {
        usage("fuzz <seed> <count>");
        return;
    }
    std::string fileName = "fuzz_" + seedArg + ".txt";
    std::ofstream file(fileName.c_str());
    if (!file.is_open()) {
        out_ << "error: cannot write " << fileName << "\n";
        return;
    }
    file << FUZZ_HEADER << "\n";  // tells run to replay it in the fuzzer's setup
    NullBuffer nb;
    std::ostream quiet(&nb);
    long ran = 0;
    bool failed = false;
    {
        Engine sub(quiet, out_, BPLUS_FUZZ_ORDER);  // empty engine, order 3
        sub.setCheck(true);
        Fuzzer fz(sub, seed, file);
        sub.src_ = &fz;
        for (unsigned long long i = 0; i < count; ++i) {
            std::string cmd = fz.generate();
            file << cmd << "\n";  // written before it runs, so a failing run ends with it
            file.flush();
            ++sub.tick_;
            sub.execute(cmd);
            ++ran;
            if (sub.invariantFailed()) {
                failed = true;
                break;
            }
        }
        if (!failed) {
            out_ << "fuzz " << seedArg << ": " << ran << " commands run, written to " << fileName << "\n";
            out_ << "invariants: all ok (checked after " << sub.checkedCount() << " commands)\n";
        } else {
            out_ << "fuzz " << seedArg << ": stopped after " << ran << " commands, written to "
                 << fileName << "\n";
        }
    }
}
