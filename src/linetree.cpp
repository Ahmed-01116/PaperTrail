// linetree.cpp - order-statistic AVL tree implementation.
#include "linetree.h"

// Puts v in the place of u under u's parent (or as the root).
void LineTree::replaceChild(LineNode* u, LineNode* v) {
    if (!u->parent) root_ = v;
    else if (u->parent->left == u) u->parent->left = v;
    else u->parent->right = v;
    if (v) v->parent = u->parent;
}

// Left rotation: x's right child y moves up, x becomes y's left child and
// y's old left subtree becomes x's right subtree. Heights and sizes of x and
// y are recomputed; parent pointers of all three moved links are fixed.
LineNode* LineTree::rotateLeft(LineNode* x) {
    LineNode* y = x->right;
    x->right = y->left;
    if (y->left) y->left->parent = x;
    replaceChild(x, y);
    y->left = x;
    x->parent = y;
    update(x);  // x is now below y, so update it first
    update(y);
    return y;
}

LineNode* LineTree::rotateRight(LineNode* x) {
    LineNode* y = x->left;
    x->left = y->right;
    if (y->right) y->right->parent = x;
    replaceChild(x, y);
    y->right = x;
    x->parent = y;
    update(x);
    update(y);
    return y;
}

// Walks from x to the root, fixing heights and sizes and rotating where a
// balance factor reaches +-2. Sizes change on every ancestor, so the walk
// always goes all the way up (O(log N) steps).
void LineTree::fixUp(LineNode* x) {
    while (x) {
        update(x);
        int bal = h(x->left) - h(x->right);
        if (bal > 1) {
            if (h(x->left->left) < h(x->left->right)) rotateLeft(x->left);  // left-right case
            x = rotateRight(x);
        } else if (bal < -1) {
            if (h(x->right->right) < h(x->right->left)) rotateRight(x->right);  // right-left case
            x = rotateLeft(x);
        }
        x = x->parent;
    }
}

void LineTree::insertAfter(LineNode* anchor, LineNode* n) {
    n->left = n->right = n->parent = nullptr;
    n->height = n->size = 1;
    if (!root_) {
        root_ = n;
        return;
    }
    LineNode* p;
    if (!anchor) {
        // Top of the document: left child of the leftmost node.
        p = root_;
        while (p->left) p = p->left;
        p->left = n;
    } else if (!anchor->right) {
        p = anchor;
        p->right = n;
    } else {
        // Left child of the leftmost node of the anchor's right subtree
        // (the anchor's in-order successor).
        p = anchor->right;
        while (p->left) p = p->left;
        p->left = n;
    }
    n->parent = p;
    fixUp(p);
}

void LineTree::erase(LineNode* z) {
    if (!z->left || !z->right) {
        LineNode* child = z->left ? z->left : z->right;
        LineNode* p = z->parent;
        replaceChild(z, child);
        fixUp(p);
    } else {
        // Two children: the successor s takes z's place (nodes are relinked,
        // not copied, because the LineID map points at them).
        LineNode* s = z->right;
        while (s->left) s = s->left;
        LineNode* start;
        if (s->parent != z) {
            start = s->parent;
            replaceChild(s, s->right);  // s has no left child
            s->right = z->right;
            s->right->parent = s;
        } else {
            start = s;
        }
        replaceChild(z, s);
        s->left = z->left;
        s->left->parent = s;
        fixUp(start);
    }
    z->left = z->right = z->parent = nullptr;
    z->height = z->size = 1;
}

LineNode* LineTree::select(int k) const {
    LineNode* n = root_;
    while (n) {
        int ls = sz(n->left);
        if (k <= ls) n = n->left;
        else if (k == ls + 1) return n;
        else {
            k -= ls + 1;
            n = n->right;
        }
    }
    return nullptr;
}

int LineTree::rank(const LineNode* n) const {
    int r = sz(n->left) + 1;
    while (n->parent) {
        if (n == n->parent->right) r += sz(n->parent->left) + 1;
        n = n->parent;
    }
    return r;
}

LineNode* LineTree::first() const {
    LineNode* n = root_;
    if (!n) return nullptr;
    while (n->left) n = n->left;
    return n;
}

LineNode* LineTree::last() const {
    LineNode* n = root_;
    if (!n) return nullptr;
    while (n->right) n = n->right;
    return n;
}

LineNode* LineTree::successor(LineNode* n) {
    if (n->right) {
        n = n->right;
        while (n->left) n = n->left;
        return n;
    }
    while (n->parent && n == n->parent->right) n = n->parent;
    return n->parent;
}

void LineTree::freeRec(LineNode* n) {
    if (!n) return;
    freeRec(n->left);
    freeRec(n->right);
    delete n;
}

void LineTree::clear() {
    freeRec(root_);
    root_ = nullptr;
}

bool LineTree::verifyRec(const LineNode* n, const LineNode* parent, int& height,
                         int& size, std::string& detail) const {
    if (!n) {
        height = 0;
        size = 0;
        return true;
    }
    if (n->parent != parent) {
        detail = "node L" + std::to_string(n->id) + ", wrong parent pointer";
        return false;
    }
    int hl, sl, hr, sr;
    if (!verifyRec(n->left, n, hl, sl, detail)) return false;
    if (!verifyRec(n->right, n, hr, sr, detail)) return false;
    int bal = hl - hr;
    if (bal > 1 || bal < -1) {
        detail = "node L" + std::to_string(n->id) + ", balance factor " + std::to_string(bal);
        return false;
    }
    height = 1 + (hl > hr ? hl : hr);
    size = 1 + sl + sr;
    if (n->height != height) {
        detail = "node L" + std::to_string(n->id) + ", height " + std::to_string(n->height) +
                 " should be " + std::to_string(height);
        return false;
    }
    if (n->size != size) {
        detail = "node L" + std::to_string(n->id) + ", size " + std::to_string(n->size) +
                 " should be " + std::to_string(size);
        return false;
    }
    return true;
}

bool LineTree::verify(std::string& detail) const {
    int h, s;
    return verifyRec(root_, nullptr, h, s, detail);
}

// ---------------------------------------------------------------------------
// DocText
// ---------------------------------------------------------------------------
LineNode* DocText::insertLine(unsigned long long id, unsigned long long anchorId, const std::string& text,
                              const std::string& author) {
    LineNode* anchor = anchorId ? find(anchorId) : nullptr;
    LineNode* n = new LineNode(id, text, author);
    tree.insertAfter(anchor, n);
    map.put(id, n);
    return n;
}

void DocText::eraseLine(unsigned long long id) {
    LineNode* n = find(id);
    if (!n) return;
    tree.erase(n);
    map.remove(id);
    delete n;
}

void DocText::copyFrom(const DocText& src) {
    map.clear();
    tree.copyFrom(src.tree, [this](LineNode* n) { map.put(n->id, n); });
}
