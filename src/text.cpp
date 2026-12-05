// text.cpp - line operations, staging, save, discard, show, authors.
#include "engine.h"

static const char* opName(int t) {
    return t == OP_INSERT ? "InsertLine" : (t == OP_DELETE ? "DeleteLine" : "EditLine");
}

// Applies an op forward. Ops name lines by LineID, never by line number.
void Engine::applyOp(DocText& t, const Op& op) {
    if (op.type == OP_INSERT) {
        t.insertLine(op.line, op.anchor, op.newText, op.author);
    } else if (op.type == OP_DELETE) {
        t.eraseLine(op.line);
    } else {
        LineNode* n = t.find(op.line);
        if (n) {
            n->text = op.newText;
            n->author = op.author;
        }
    }
}

// Applies the inverse: Insert -> Delete, Delete -> Insert after prevLineID,
// Edit -> Edit with old and new swapped.
void Engine::applyInverse(DocText& t, const Op& op) {
    if (op.type == OP_INSERT) {
        t.eraseLine(op.line);
    } else if (op.type == OP_DELETE) {
        t.insertLine(op.line, op.anchor, op.oldText, op.oldAuthor);
    } else {
        LineNode* n = t.find(op.line);
        if (n) {
            n->text = op.oldText;
            n->author = op.oldAuthor;
        }
    }
}

// The edit is applied to the working tree at once and queued for save.
void Engine::stageOp(Op* op) {
    applyOp(cur_->text, *op);
    cur_->staged.push(op);
    out_ << "staged " << opName(op->type) << "(L" << op->line << ")\n";
}

// Prints one warning per blocked word found among the line's whole tokens.
void Engine::warnBlocked(const std::string& text, int lineNo) {
    if (blocked_.size() == 0) return;
    DynArray<std::string> toks, warned;
    tokenize(text, toks);
    for (int i = 0; i < toks.size(); ++i) {
        if (!checkToken(toks[i])) continue;
        bool done = false;
        for (int j = 0; j < warned.size() && !done; ++j) done = warned[j] == toks[i];
        if (done) continue;
        warned.push(toks[i]);
        out_ << "warning: line " << lineNo << " contains blocked word \"" << toks[i] << "\"\n";
    }
}

int Engine::blockedLines(const Doc* d) const {
    if (blocked_.size() == 0) return 0;
    int count = 0;
    d->text.forEachLine([&](LineNode* n) {
        DynArray<std::string> toks;
        tokenize(n->text, toks);
        for (int i = 0; i < toks.size(); ++i) {
            if (isBlockedQuiet(toks[i])) {
                ++count;
                break;
            }
        }
    });
    return count;
}

// Prints the documents embedded by one line, indented four spaces per level.
void Engine::showEmbeds(const Doc* host, const std::string& text, int level,
                        DynArray<unsigned long long>& expanding) {
    DynArray<std::string> raw;
    extractRefs(text, G_EMBED, raw);
    if (raw.empty()) return;
    std::string indent((size_t)level * 4, ' ');
    for (int i = 0; i < raw.size(); ++i) {
        Doc* t = liveDocAt(resolveRef(host->node->parent, raw[i]));
        if (!t) continue;
        bool busy = false;
        for (int j = 0; j < expanding.size() && !busy; ++j) busy = expanding[j] == t->id;
        if (busy) {
            out_ << indent << "[embed cycle skipped]\n";
            continue;
        }
        if (level > EMBED_MAX_DEPTH) continue;  // nesting limit
        expanding.push(t->id);
        t->text.forEachLine([&](LineNode* n) {
            out_ << indent << "[" << n->author << "] " << n->text << "\n";
            showEmbeds(t, n->text, level + 1, expanding);
        });
        expanding.popBack();
    }
}

void Engine::cmdShow() {
    if (!needDoc()) return;
    Doc* d = cur_;
    int k = 0;
    DynArray<unsigned long long> expanding;
    expanding.push(d->id);
    d->text.forEachLine([&](LineNode* n) {
        out_ << ++k << " [" << n->author << "] " << n->text << "\n";
        showEmbeds(d, n->text, 1, expanding);
    });
    out_ << d->node->name << " | head c" << d->head->id << " | "
         << plural(d->text.lines(), "line", "lines") << " | staged " << d->staged.size()
         << " | links out " << d->g[G_LINK].out.size() << " | backlinks "
         << d->g[G_LINK].in.size() << " | blocked " << blockedLines(d) << "\n";
}

// Lines per author, in order of first appearance, in one pass.
void Engine::cmdAuthors() {
    if (!needDoc()) return;
    DynArray<std::string> names;
    DynArray<int> counts;
    HashMap<std::string, int> slot;
    cur_->text.forEachLine([&](LineNode* n) {
        int* s = slot.find(n->author);
        if (s) {
            ++counts[*s];
        } else {
            slot.put(n->author, names.size());
            names.push(n->author);
            counts.push(1);
        }
    });
    for (int i = 0; i < names.size(); ++i)
        out_ << names[i] << " " << plural(counts[i], "line", "lines") << "\n";
}

void Engine::cmdSave() {
    if (!needDoc()) return;
    Doc* d = cur_;
    int n = d->staged.size();
    if (n == 0) {
        out_ << "nothing to save\n";
        return;
    }
    DynArray<Op*> ops;
    for (int i = 0; i < n; ++i) ops.push(d->staged.get(i));
    // Embed edges first: one cycle rejects the whole save and rolls back.
    DynArray<RefDelta> log;
    std::string cycle;
    if (!applyEmbedOps(d, &ops[0], n, log, cycle)) {
        out_ << "error: save rejected, it would create an embed cycle\n  " << cycle << "\n";
        return;
    }
    Commit* c = newCommit(d->head, nullptr);  // copies the parent's Bloom filter
    for (int i = 0; i < n; ++i) {
        c->ops.push(ops[i]);
        addTokensToBloom(c->bloom, *ops[i]);
        indexOp(d, *ops[i]);
    }
    applyLinkOps(d, &ops[0], n);
    // The staged queue's ops now belong to the commit.
    while (!d->staged.empty()) d->staged.pop();
    d->staged.clear();
    Commit* old = d->head;
    addRef(c);       // head reference
    d->head = c;
    dropRef(old);    // old head: -1 head, but +1 child from newCommit
    d->modified = now();
    out_ << "saved c" << c->id << " (" << plural(n, "op", "ops") << ")\n";
}

void Engine::cmdDiscard() {
    if (!needDoc()) return;
    Doc* d = cur_;
    int n = d->staged.size();
    if (n == 0) {
        out_ << "nothing to discard\n";
        return;
    }
    // Inverses in reverse order (iterate the queue backwards).
    for (int i = n - 1; i >= 0; --i) {
        applyInverse(d->text, *d->staged.get(i));
        delete d->staged.get(i);
    }
    d->staged.clear();
    out_ << "discarded " << plural(n, "staged op", "staged ops") << "\n";
}
