// bptree.cpp - B+ tree inverted index implementation.
#include "bptree.h"

BPlusTree::BPlusTree(int order) : root_(nullptr), m_(order < 3 ? 3 : order) {}

BPlusTree::~BPlusTree() { freeRec(root_); }

BNode* BPlusTree::newNode(bool leaf) {
    BNode* n = new BNode;
    n->leaf = leaf;
    n->n = 0;
    n->keys = new std::string[m_];
    n->kids = leaf ? nullptr : new BNode*[m_ + 1];
    n->vals = leaf ? new PostingList*[m_] : nullptr;
    n->next = nullptr;
    return n;
}

void BPlusTree::freeNode(BNode* n) {
    delete[] n->keys;
    delete[] n->kids;
    delete[] n->vals;
    delete n;
}

void BPlusTree::freeRec(BNode* n) {
    if (!n) return;
    if (n->leaf) {
        for (int i = 0; i < n->n; ++i) delete n->vals[i];
    } else {
        for (int i = 0; i <= n->n; ++i) freeRec(n->kids[i]);
    }
    freeNode(n);
}

// Index of the child to descend into: the number of keys <= key, so equal
// keys go right (a separator is the smallest key of its right subtree).
int BPlusTree::childIndex(BNode* node, const std::string& key) const {
    int i = 0;
    while (i < node->n && node->keys[i] <= key) ++i;
    return i;
}

bool BPlusTree::hasPosting(const PostingList& l, unsigned long long file, unsigned long long line) {
    int lo = 0, hi = l.size() - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const Posting& p = l[mid];
        if (p.file == file && p.line == line) return true;
        if (p.file < file || (p.file == file && p.line < line)) lo = mid + 1;
        else hi = mid - 1;
    }
    return false;
}

// Sorted insert by (file, line); duplicates are ignored.
static void addToList(PostingList& l, unsigned long long file, unsigned long long line) {
    int lo = 0, hi = l.size();
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        const Posting& p = l[mid];
        if (p.file < file || (p.file == file && p.line < line)) lo = mid + 1;
        else hi = mid;
    }
    if (lo < l.size() && l[lo].file == file && l[lo].line == line) return;
    Posting np;
    np.file = file;
    np.line = line;
    l.insertAt(lo, np);
}

void BPlusTree::addPosting(const std::string& key, unsigned long long file, unsigned long long line) {
    if (!root_) {
        root_ = newNode(true);
        root_->keys[0] = key;
        root_->vals[0] = new PostingList;
        root_->n = 1;
        addToList(*root_->vals[0], file, line);
        return;
    }
    std::string upKey;
    BNode* right = nullptr;
    insertRec(root_, key, file, line, upKey, right);
    if (right) {
        // The root split: grow a new root, the tree gets one level taller.
        BNode* r = newNode(false);
        r->keys[0] = upKey;
        r->kids[0] = root_;
        r->kids[1] = right;
        r->n = 1;
        root_ = r;
    }
}

void BPlusTree::insertRec(BNode* node, const std::string& key, unsigned long long file, unsigned long long line,
                          std::string& upKey, BNode*& newRight) {
    newRight = nullptr;
    if (node->leaf) {
        int i = 0;
        while (i < node->n && node->keys[i] < key) ++i;
        if (i < node->n && node->keys[i] == key) {
            addToList(*node->vals[i], file, line);
            return;
        }
        for (int j = node->n; j > i; --j) {
            node->keys[j] = node->keys[j - 1];
            node->vals[j] = node->vals[j - 1];
        }
        node->keys[i] = key;
        node->vals[i] = new PostingList;
        addToList(*node->vals[i], file, line);
        ++node->n;
        if (node->n > m_ - 1) {
            // Leaf split: the left keeps floor(n/2) keys and the first key of
            // the new right leaf is COPIED up.
            int leftCount = node->n / 2;
            BNode* r = newNode(true);
            for (int j = leftCount; j < node->n; ++j) {
                r->keys[j - leftCount] = node->keys[j];
                r->vals[j - leftCount] = node->vals[j];
                node->keys[j].clear();
            }
            r->n = node->n - leftCount;
            node->n = leftCount;
            r->next = node->next;
            node->next = r;
            upKey = r->keys[0];
            newRight = r;
        }
        return;
    }
    int ci = childIndex(node, key);
    std::string childUp;
    BNode* childRight = nullptr;
    insertRec(node->kids[ci], key, file, line, childUp, childRight);
    if (!childRight) return;
    for (int j = node->n; j > ci; --j) {
        node->keys[j] = node->keys[j - 1];
        node->kids[j + 1] = node->kids[j];
    }
    node->keys[ci] = childUp;
    node->kids[ci + 1] = childRight;
    ++node->n;
    if (node->n > m_ - 1) {
        // Internal split: the middle key MOVES up.
        int mid = node->n / 2;
        BNode* r = newNode(false);
        upKey = node->keys[mid];
        int rn = 0;
        for (int j = mid + 1; j < node->n; ++j) r->keys[rn++] = node->keys[j];
        for (int j = mid + 1; j <= node->n; ++j) r->kids[j - mid - 1] = node->kids[j];
        r->n = rn;
        for (int j = mid; j < node->n; ++j) node->keys[j].clear();
        node->n = mid;
        newRight = r;
    }
}

const PostingList* BPlusTree::lookup(const std::string& key) const {
    BNode* n = root_;
    if (!n) return nullptr;
    while (!n->leaf) n = n->kids[childIndex(n, key)];
    for (int i = 0; i < n->n; ++i)
        if (n->keys[i] == key) return n->vals[i];
    return nullptr;
}

void BPlusTree::lowerBound(const std::string& prefix, BNode*& leaf, int& idx) const {
    leaf = nullptr;
    idx = 0;
    BNode* n = root_;
    if (!n) return;
    while (!n->leaf) n = n->kids[childIndex(n, prefix)];
    int i = 0;
    while (i < n->n && n->keys[i] < prefix) ++i;
    if (i == n->n) {  // everything here is smaller: continue in the next leaf
        n = n->next;
        i = 0;
    }
    leaf = n;
    idx = i;
}

BNode* BPlusTree::firstLeaf() const {
    BNode* n = root_;
    if (!n) return nullptr;
    while (!n->leaf) n = n->kids[0];
    return n;
}

void BPlusTree::removePosting(const std::string& key, unsigned long long file, unsigned long long line) {
    BNode* n = root_;
    if (!n) return;
    while (!n->leaf) n = n->kids[childIndex(n, key)];
    for (int i = 0; i < n->n; ++i) {
        if (n->keys[i] != key) continue;
        PostingList& l = *n->vals[i];
        for (int j = 0; j < l.size(); ++j) {
            if (l[j].file == file && l[j].line == line) {
                l.removeAt(j);
                break;
            }
        }
        if (l.empty()) deleteKey(key);
        return;
    }
}

void BPlusTree::deleteKey(const std::string& key) {
    if (!root_) return;
    deleteRec(root_, key);
    if (!root_->leaf && root_->n == 0) {
        // The root is left with one child: the tree gets one level shorter.
        BNode* old = root_;
        root_ = root_->kids[0];
        freeNode(old);
    } else if (root_->leaf && root_->n == 0) {
        freeNode(root_);
        root_ = nullptr;
    }
}

void BPlusTree::deleteRec(BNode* node, const std::string& key) {
    if (node->leaf) {
        for (int i = 0; i < node->n; ++i) {
            if (node->keys[i] != key) continue;
            delete node->vals[i];
            for (int j = i; j + 1 < node->n; ++j) {
                node->keys[j] = node->keys[j + 1];
                node->vals[j] = node->vals[j + 1];
            }
            --node->n;
            node->keys[node->n].clear();
            return;
        }
        return;
    }
    int ci = childIndex(node, key);
    deleteRec(node->kids[ci], key);
    // Refresh first: a merge may pull a separator down into a child, and it
    // must not carry the key that was just deleted.
    refreshSeparators(node);
    if (underflow(node->kids[ci])) {
        fixChild(node, ci);
        refreshSeparators(node);
    }
}

// Repairs kids[i] of parent after an underflow: borrow from a sibling that
// has more than the minimum (left first), otherwise merge with a sibling.
void BPlusTree::fixChild(BNode* parent, int i) {
    BNode* c = parent->kids[i];
    BNode* left = i > 0 ? parent->kids[i - 1] : nullptr;
    BNode* right = i < parent->n ? parent->kids[i + 1] : nullptr;
    if (left && canLend(left)) {
        // Shift c right by one slot and take the last item of the left sibling.
        if (c->leaf) {
            for (int j = c->n; j > 0; --j) {
                c->keys[j] = c->keys[j - 1];
                c->vals[j] = c->vals[j - 1];
            }
            c->keys[0] = left->keys[left->n - 1];
            c->vals[0] = left->vals[left->n - 1];
            left->keys[left->n - 1].clear();
            --left->n;
            ++c->n;
            parent->keys[i - 1] = c->keys[0];
        } else {
            for (int j = c->n; j > 0; --j) c->keys[j] = c->keys[j - 1];
            for (int j = c->n + 1; j > 0; --j) c->kids[j] = c->kids[j - 1];
            c->keys[0] = parent->keys[i - 1];       // separator comes down
            c->kids[0] = left->kids[left->n];
            parent->keys[i - 1] = left->keys[left->n - 1];  // left's last key goes up
            left->keys[left->n - 1].clear();
            --left->n;
            ++c->n;
        }
    } else if (right && canLend(right)) {
        if (c->leaf) {
            c->keys[c->n] = right->keys[0];
            c->vals[c->n] = right->vals[0];
            ++c->n;
            for (int j = 0; j + 1 < right->n; ++j) {
                right->keys[j] = right->keys[j + 1];
                right->vals[j] = right->vals[j + 1];
            }
            --right->n;
            right->keys[right->n].clear();
            parent->keys[i] = right->keys[0];
        } else {
            c->keys[c->n] = parent->keys[i];
            c->kids[c->n + 1] = right->kids[0];
            ++c->n;
            parent->keys[i] = right->keys[0];
            for (int j = 0; j + 1 < right->n; ++j) right->keys[j] = right->keys[j + 1];
            for (int j = 0; j < right->n; ++j) right->kids[j] = right->kids[j + 1];
            --right->n;
            right->keys[right->n].clear();
        }
    } else if (left) {
        mergeKids(parent, i - 1);
    } else {
        mergeKids(parent, i);
    }
}

// Merges kids[j+1] into kids[j] and removes separator j from the parent.
void BPlusTree::mergeKids(BNode* parent, int j) {
    BNode* L = parent->kids[j];
    BNode* R = parent->kids[j + 1];
    if (L->leaf) {
        for (int x = 0; x < R->n; ++x) {
            L->keys[L->n + x] = R->keys[x];
            L->vals[L->n + x] = R->vals[x];
        }
        L->n += R->n;
        L->next = R->next;
    } else {
        L->keys[L->n] = parent->keys[j];  // the separator is pulled down
        for (int x = 0; x < R->n; ++x) L->keys[L->n + 1 + x] = R->keys[x];
        for (int x = 0; x <= R->n; ++x) L->kids[L->n + 1 + x] = R->kids[x];
        L->n += 1 + R->n;
    }
    freeNode(R);  // its lists/children now belong to L
    for (int x = j; x + 1 < parent->n; ++x) parent->keys[x] = parent->keys[x + 1];
    for (int x = j + 1; x < parent->n; ++x) parent->kids[x] = parent->kids[x + 1];
    --parent->n;
    parent->keys[parent->n].clear();
}

const std::string& BPlusTree::minKey(BNode* n) {
    while (!n->leaf) n = n->kids[0];
    return n->keys[0];
}

// Re-derives each separator from the smallest key of its right subtree, so
// deleting a key that was also a separator leaves no stale copy behind.
void BPlusTree::refreshSeparators(BNode* node) {
    for (int j = 0; j < node->n; ++j) {
        BNode* k = node->kids[j + 1];
        BNode* x = k;
        while (!x->leaf) x = x->kids[0];
        if (x->n > 0) node->keys[j] = minKey(k);
    }
}

bool BPlusTree::verifyRec(BNode* n, int depth, int& leafDepth, const std::string* lo,
                          const std::string* hi, bool isRoot, std::string& detail) const {
    for (int i = 0; i + 1 < n->n; ++i) {
        if (!(n->keys[i] < n->keys[i + 1])) {
            detail = "keys out of order at \"" + n->keys[i] + "\"";
            return false;
        }
    }
    for (int i = 0; i < n->n; ++i) {
        if ((lo && n->keys[i] < *lo) || (hi && !(n->keys[i] < *hi))) {
            detail = "key \"" + n->keys[i] + "\" outside its separator range";
            return false;
        }
    }
    if (n->leaf) {
        if (n->n > m_ - 1 || (!isRoot && n->n < minLeafKeys()) || n->n == 0) {
            detail = "leaf fill " + std::to_string(n->n) + " out of range";
            return false;
        }
        for (int i = 0; i < n->n; ++i) {
            if (!n->vals[i] || n->vals[i]->empty()) {
                detail = "empty posting list for \"" + n->keys[i] + "\"";
                return false;
            }
        }
        if (leafDepth < 0) leafDepth = depth;
        else if (leafDepth != depth) {
            detail = "leaves at different depths";
            return false;
        }
        return true;
    }
    int kids = n->n + 1;
    if (kids > m_ || (isRoot && kids < 2) || (!isRoot && kids < minKids())) {
        detail = "internal node with " + std::to_string(kids) + " children";
        return false;
    }
    for (int i = 0; i <= n->n; ++i) {
        const std::string* clo = i == 0 ? lo : &n->keys[i - 1];
        const std::string* chi = i == n->n ? hi : &n->keys[i];
        if (!verifyRec(n->kids[i], depth + 1, leafDepth, clo, chi, false, detail)) return false;
        if (i > 0 && minKey(n->kids[i]) != n->keys[i - 1]) {
            detail = "stale separator \"" + n->keys[i - 1] + "\"";
            return false;
        }
    }
    return true;
}

bool BPlusTree::verify(std::string& detail) const {
    if (!root_) return true;
    int leafDepth = -1;
    if (!verifyRec(root_, 0, leafDepth, nullptr, nullptr, true, detail)) return false;
    // Leaf links: walking the chain must visit keys in strictly increasing order.
    BNode* l = firstLeaf();
    const std::string* prev = nullptr;
    while (l) {
        for (int i = 0; i < l->n; ++i) {
            if (prev && !(*prev < l->keys[i])) {
                detail = "leaf links out of order at \"" + l->keys[i] + "\"";
                return false;
            }
            prev = &l->keys[i];
        }
        l = l->next;
    }
    return true;
}
