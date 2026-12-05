// linetree.h - order-statistic AVL tree holding the lines of one document.
// The in-order sequence of nodes is the line order; there are no keys.
// Every node stores its subtree size so select(k) and rank(node) are
// O(log N). DocText pairs the tree with the LineID -> node hash map.
#ifndef PT_LINETREE_H
#define PT_LINETREE_H

#include <string>
#include "ds.h"

struct LineNode {
    unsigned long long id;          // LineID
    std::string text;     // current text of the line
    std::string author;   // author of the last insert/edit
    LineNode* left;
    LineNode* right;
    LineNode* parent;
    int height;           // leaf = 1
    int size;             // nodes in this subtree
    LineNode(unsigned long long i, const std::string& t, const std::string& a)
        : id(i), text(t), author(a), left(nullptr), right(nullptr),
          parent(nullptr), height(1), size(1) {}
};

class LineTree {
public:
    LineTree() : root_(nullptr) {}
    ~LineTree() { clear(); }
    LineTree(const LineTree&) = delete;
    LineTree& operator=(const LineTree&) = delete;

    int size() const { return root_ ? root_->size : 0; }
    LineNode* root() const { return root_; }

    // Links n in directly after anchor (anchor == nullptr: at the top),
    // then rebalances. O(log N).
    void insertAfter(LineNode* anchor, LineNode* n);
    // Unlinks n (does not delete it) and rebalances. O(log N).
    void erase(LineNode* n);
    // Node at line k (1-based), or nullptr. O(log N).
    LineNode* select(int k) const;
    // Line number of n. O(log N).
    int rank(const LineNode* n) const;
    LineNode* last() const;
    static LineNode* successor(LineNode* n);
    LineNode* first() const;

    // Deletes every node.
    void clear();
    // Exchanges contents with another tree (used by merge to swap in the copy).
    void swapWith(LineTree& o) { LineNode* t = root_; root_ = o.root_; o.root_ = t; }
    // Makes this tree a deep copy of src with the same shape; every new node
    // is reported to the callback so the caller can fill its LineID map.
    template <class F>
    void copyFrom(const LineTree& src, F onNode) {
        clear();
        root_ = copyRec(src.root_, nullptr, onNode);
    }

    // Invariant check: returns false and fills detail on the first problem.
    bool verify(std::string& detail) const;

    static int h(const LineNode* n) { return n ? n->height : 0; }
    static int sz(const LineNode* n) { return n ? n->size : 0; }

private:
    void update(LineNode* n) {
        int hl = h(n->left), hr = h(n->right);
        n->height = 1 + (hl > hr ? hl : hr);
        n->size = 1 + sz(n->left) + sz(n->right);
    }
    void replaceChild(LineNode* u, LineNode* v);  // puts v where u was
    LineNode* rotateLeft(LineNode* x);
    LineNode* rotateRight(LineNode* x);
    void fixUp(LineNode* x);
    static void freeRec(LineNode* n);
    bool verifyRec(const LineNode* n, const LineNode* parent, int& height,
                   int& size, std::string& detail) const;

    template <class F>
    static LineNode* copyRec(const LineNode* s, LineNode* parent, F& onNode) {
        if (!s) return nullptr;
        LineNode* n = new LineNode(s->id, s->text, s->author);
        n->height = s->height;
        n->size = s->size;
        n->parent = parent;
        onNode(n);
        n->left = copyRec(s->left, n, onNode);
        n->right = copyRec(s->right, n, onNode);
        return n;
    }

    LineNode* root_;
};

// The text of a document: AVL tree + LineID map (O(1) lookup of a line).
struct DocText {
    LineTree tree;
    HashMap<unsigned long long, LineNode*> map;

    int lines() const { return tree.size(); }
    LineNode* find(unsigned long long id) const {
        LineNode* const* p = map.find(id);
        return p ? *p : nullptr;
    }
    // Inserts a new line after anchorId (0 = top). The anchor must exist.
    LineNode* insertLine(unsigned long long id, unsigned long long anchorId, const std::string& text,
                         const std::string& author);
    // Removes and deletes the line.
    void eraseLine(unsigned long long id);
    // Deep copy of src (same shape, same LineIDs).
    void copyFrom(const DocText& src);
    void clear() {
        tree.clear();
        map.clear();
    }
    // Visits the lines in order using an explicit stack.
    template <class F>
    void forEachLine(F f) const {
        Stack<LineNode*> st;
        LineNode* cur = tree.root();
        while (cur || !st.empty()) {
            while (cur) {
                st.push(cur);
                cur = cur->left;
            }
            cur = st.pop();
            f(cur);
            cur = cur->right;
        }
    }
};

#endif
