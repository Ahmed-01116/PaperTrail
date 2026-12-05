#include "engine.h"

static const int TOUCH_EDIT = 1;
static const int TOUCH_DELETE = 2;

static const int CHOICE_ABORT = 0;
static const int CHOICE_KEEP = 1;
static const int CHOICE_TAKE = 2;
/*line Id har line ki pahchaan ha line add ya delete karna sa line number change hota ha 
merge ka lia line ID use hoti ha */
/*changes ka different operations han new line , delete line , edit line */
/*har Fork sa do document ki history alag ho jati ha wo jagah Least common ancestor ha yani akhari 
commit jo dono files ka tha*/
/*merge ka idea ya ha ka LCA ka baad jo operations hain unko doosri file pa cha*/
static Op* makeOp(int t, unsigned long long line, unsigned long long anchor) {
    /*new operation ka lia memory allocate kro type ma kiya insert delete edit? 
    line ID kon si ha jis pa ya kamm hona ha*/
    Op* op = new Op; 
    op->type = t;
    op->line = line;
    // kis line ke baad (sirf insert/delete ke liye)
    op->anchor = anchor;
    return op;
}

void Engine::cmdMerge(const string& inArg, const string& curArg) {
    Doc* inc = resolveDoc(inArg); // incoming document and check
    if (!inc){
        return;
    }
    Doc* tgt = resolveDoc(curArg); // target document and check
    if (!tgt){ 
        return;
    }
    if (inc == tgt) {  // same document ka merge nai ho sakta
        out_ << "error: a document cannot be merged into itself\n";
        return;
    }
    //Agar kisi document mein unsaved (staged) changes hain to merge mana hai Pehle save ya discard karo
    if (tgt->staged.size() > 0 || inc->staged.size() > 0) {
        Doc* d = tgt->staged.size() > 0 ? tgt : inc;
        out_ << "error: " << displayName(d) << " has staged changes; save or discard first\n";
        return;
    }

    // Stamp both ancestor sets (as for common) and find the LCA.
    unsigned long long sa = ++stamp_, sb = ++stamp_;
    DynArray<Commit*> seenIn, seenTgt;

    stampAncestors(inc->head, true, sa, seenIn); //incoming pr markA sa likh do 
    stampAncestors(tgt->head, false, sb, seenTgt);//target pr markB sa likh do
    Commit* base = nullptr;

    for (int i = 0; i < seenIn.size(); ++i) {
        Commit* c = seenIn[i];
        if (c->markB != sb) {
            continue;
        }
        if (!base || c->depth > base->depth || (c->depth == base->depth && c->id < base->id)){
            base = c;//depth zaida wala common commit is LCA 
        }
    }
    if (!base) {//No common ancestor found, merge not possible
        out_ << "error: " << displayName(inc) << " and " << displayName(tgt)
             << " share no common ancestor\n";
        return;
    }
    
    if (inc->head->markB == sb) {  // incoming head is already an ancestor of the target
        out_ << "already up to date\n";
        return;
    }

    //Incoming commits ka head sa peecah chalo jab tk target ki history wala commit na mil jay 
    //stack ma dalta raho
    //so they replay oldest-first.
    Stack<Commit*> replay;
    for (Commit* c = inc->head; c && c->markB != sb; c = c->p1){
        replay.push(c);
    }
    

    HashMap<unsigned long long, int> touched;   // line ID -> TOUCH_EDIT / TOUCH_DELETE flags
    HashMap<unsigned long long, Op*> lastDelete;  // most recent DeleteLine per line

    for (Commit* c = tgt->head; c && c->markA != sa; c = c->p1) {
        for (int i = c->ops.size() - 1; i >= 0; --i) {
            Op* op = c->ops.get(i);
            if (op->type == OP_INSERT){
                continue;
            }
            int* f = touched.find(op->line);
            int flag = op->type == OP_EDIT ? TOUCH_EDIT : TOUCH_DELETE;
            if (f){
                *f |= flag;
            }
            else {
                touched.put(op->line, flag);
            }
            if (op->type == OP_DELETE && !lastDelete.contains(op->line)){
                lastDelete.put(op->line, op);
            }
        }
    }

    DocText W;  // working copy of the target's text
    W.copyFrom(tgt->text);
    HashMap<unsigned long long, int> remembered;  // answer per LineID for this merge
    DynArray<Op*> applied;

    int nApplied = 0, nSkipped = 0, nKept = 0, nNoted = 0;
    bool aborted = false;
    // Blocklist checks during the replay count avoided exact lookups; a merge
    // that is aborted or rejected must leave that counter unchanged too.
    const long avoidedBefore = avoided_;

    // Asks  keep / take / abort for a conflict on one line.
    auto decide = [&](unsigned long long line, const char* kind, const string* current,
                      const string* incoming) -> int {
        int* r = remembered.find(line);
        
        if (r)
            return *r;

        out_ << "conflict on L" << line << " (" << kind << ")\n";
        out_ << "  current : " << (current ? "\"" + *current + "\"" : string("(deleted)")) << "\n";
        out_ << "  incoming: " << (incoming ? "\"" + *incoming + "\"" : string("(deleted)")) << "\n";
        out_ << "choose keep or take (or abort): ";

        while (true) {
            out_.flush();
            string ans;
            if (!readAnswer(ans)) 
                return CHOICE_ABORT;  // the script ended at the prompt
            
            if (ans == "keep" || ans == "take") {
                int ch = ans == "keep" ? CHOICE_KEEP : CHOICE_TAKE;
                remembered.put(line, ch);
                return ch;
            }
            if (ans == "abort") 
                return CHOICE_ABORT;
            
            out_ << "choose keep, take or abort: ";
        }
    };

    // Anchor for a re-insert: the wanted line if present, else the end.
    auto anchorOrEnd = [&](unsigned long long wanted, bool& moved) -> unsigned long long {
        moved = false;
        if (wanted == 0 || W.find(wanted)) 
            return wanted;

        moved = true;
        LineNode* last = W.tree.last();
        return last ? last->id : 0;
    };

    while (!replay.empty() && !aborted) {
        Commit* c = replay.pop();

        for (int i = 0; i < c->ops.size() && !aborted; ++i) {
            const Op& op = *c->ops.get(i);  // get(i): the commit's queue is never popped
            const int* tf = touched.find(op.line);
            int flags = tf ? *tf : 0;
            LineNode* n = W.find(op.line);

            if (op.type == OP_INSERT) {
                if (n) { 
                    ++nSkipped;
                    continue; 
                }  // already there
                bool moved;
                unsigned long long anchor = anchorOrEnd(op.anchor, moved);
                LineNode* nn = W.insertLine(op.line, anchor, op.newText, op.author);
                Op* rec = makeOp(OP_INSERT, op.line, anchor);

                rec->newText = op.newText;
                rec->author = op.author;
                applied.push(rec);
                ++nApplied;
                if (moved) {
                    ++nNoted;
                    out_ << "note: L" << op.line << " appended at the end because its anchor L"
                         << op.anchor << " no longer exists\n";
                }
                warnBlocked(op.newText, W.tree.rank(nn));
            } 
            
            else if (op.type == OP_DELETE) {
                if (!n) { 
                    ++nSkipped; 
                    continue; 
                }

                if (flags & TOUCH_EDIT) {
                    int ch = decide(op.line, "delete vs edit", &n->text, nullptr);
                    if (ch == CHOICE_ABORT) { 
                        aborted = true; 
                        continue; 
                    }
                    if (ch == CHOICE_KEEP) { 
                        ++nKept; 
                        continue;
                    }
                }
                int r = W.tree.rank(n);
                LineNode* prev = r > 1 ? W.tree.select(r - 1) : nullptr;
                Op* rec = makeOp(OP_DELETE, op.line, prev ? prev->id : 0);
                rec->oldText = n->text;      // old text from the working copy
                rec->oldAuthor = n->author;
                rec->author = op.author;

                W.eraseLine(op.line);
                applied.push(rec);
                ++nApplied;
            } 
            
            else {  // OP_EDIT
                if (n && n->text == op.newText) { 
                    ++nSkipped;
                    continue; 
                }

                if (!n) {
                    if (!(flags & TOUCH_DELETE)) { 
                        ++nSkipped; 
                        continue; 
                    }
                    int ch = decide(op.line, "edit vs delete", nullptr, &op.newText);
                    if (ch == CHOICE_ABORT) { 
                        aborted = true; 
                        continue; 
                    }

                    if (ch == CHOICE_KEEP) { 
                        ++nKept; 
                        continue; 
                    }
                    // take: re-insert after the target DeleteLine's prevLineID
                    Op* const* del = lastDelete.find(op.line);
                    bool moved;
                    unsigned long long anchor = anchorOrEnd(del ? (*del)->anchor : 0, moved);
                    LineNode* nn = W.insertLine(op.line, anchor, op.newText, op.author);
                    Op* rec = makeOp(OP_INSERT, op.line, anchor);
                    rec->newText = op.newText;

                    rec->author = op.author;
                    applied.push(rec);
                    ++nApplied;
                    warnBlocked(op.newText, W.tree.rank(nn));
                    continue;
                }
                if (flags & TOUCH_EDIT) {
                    int ch = decide(op.line, "edit vs edit", &n->text, &op.newText);
                    if (ch == CHOICE_ABORT) { 
                        aborted = true; 
                        continue; 
                    }
                    if (ch == CHOICE_KEEP) { 
                        ++nKept; 
                        continue;
                    }
                }
                Op* rec = makeOp(OP_EDIT, op.line, 0);
                rec->oldText = n->text;
                rec->oldAuthor = n->author;
                rec->newText = op.newText;
                rec->author = op.author;
                n->text = op.newText;

                n->author = op.author;
                applied.push(rec);
                ++nApplied;
                warnBlocked(op.newText, W.tree.rank(n));
            }
        }
    }

    auto discardWork = [&]() {
        for (int i = 0; i < applied.size(); ++i) {
            delete applied[i];
        }
        W.clear();
        avoided_ = avoidedBefore;  // nothing changed, statistics included
    };

    if (aborted) {
        discardWork();
        out_ << "merge aborted, nothing changed\n";
        return;
    }

    if (W.lines() > MAX_LINES) {
        discardWork();
        out_ << "error: merge would exceed " << MAX_LINES << " lines; nothing changed\n";
        return;
    }

    DynArray<RefDelta> log;
    string cycle;
    if (applied.size() > 0 && !applyEmbedOps(tgt, &applied[0], applied.size(), log, cycle)) {
        discardWork();
        out_ << "error: merge rejected, it would create an embed cycle\n  " << cycle << "\n";
        return;
    }

    // Commit: swap the working copy in and create the merge commit.
    tgt->text.tree.swapWith(W.tree);
    tgt->text.map.swapWith(W.map);
    W.clear();
    Commit* mc = newCommit(tgt->head, inc->head);  // OR of both parents' filters
    for (int i = 0; i < applied.size(); ++i) {
        mc->ops.push(applied[i]);
        addTokensToBloom(mc->bloom, *applied[i]);
        indexOp(tgt, *applied[i]);
    }
    if (applied.size() > 0)
        applyLinkOps(tgt, &applied[0], applied.size());
    
    Commit* old = tgt->head;

    addRef(mc);

    tgt->head = mc;
    dropRef(old);
    tgt->modified = now();
    out_ << "merged " << displayName(inc) << " into " << displayName(tgt) << " as c" << mc->id << ": "
         << nApplied << " applied, " << nSkipped << " skipped, " << nKept << " kept, " << nNoted
         << " noted\n";
}
