// bptree.h - global B+ tree inverted index: token -> sorted posting list.
// The order m is a compile-time constant (BPLUS_ORDER); fuzz runs build
// their tree with BPLUS_FUZZ_ORDER = 3 to force many splits and merges.
//   internal node: at most m children (m-1 keys), at least ceil(m/2)
//                  children (the root may have 2)
//   leaf:          at most m-1 keys, at least ceil((m-1)/2)
// Leaves are linked left to right for prefix range scans.
// Separator invariant kept by insert and delete: keys[i] of an internal
// node equals the smallest key in the subtree kids[i+1] (no stale keys).
#ifndef PT_BPTREE_H
#define PT_BPTREE_H

#include <string>
#include "ds.h"

constexpr int BPLUS_ORDER = 4;
constexpr int BPLUS_FUZZ_ORDER = 3;

struct Posting {
    unsigned long long file;
    unsigned long long line;
};

typedef DynArray<Posting> PostingList;

struct BNode {
    bool leaf;
    int n;                // number of keys
    std::string* keys;    // capacity m (one spare slot for overflow)
    BNode** kids;         // capacity m+1 (internal only)
    PostingList** vals;   // capacity m (leaf only)
    BNode* next;          // leaf link
};

class BPlusTree {
public:
    explicit BPlusTree(int order);
    ~BPlusTree();
    BPlusTree(const BPlusTree&) = delete;
    BPlusTree& operator=(const BPlusTree&) = delete;

    int order() const { return m_; }
    // Adds (file, line) to the posting list of key (once only).
    void addPosting(const std::string& key, unsigned long long file, unsigned long long line);
    // Removes (file, line) from key; a key whose list becomes empty is
    // deleted from the tree (with borrow/merge repair).
    void removePosting(const std::string& key, unsigned long long file, unsigned long long line);
    // Posting list of key, or nullptr. O(log_m T).
    const PostingList* lookup(const std::string& key) const;
    // Leaf holding the first key >= prefix, and its index (leaf may be null).
    void lowerBound(const std::string& prefix, BNode*& leaf, int& idx) const;
    BNode* firstLeaf() const;
    // Deletes a whole key (and its list).
    void deleteKey(const std::string& key);
    bool empty() const { return root_ == nullptr; }
    BNode* root() const { return root_; }  // for unit tests

    // Invariant check (key order, separators, fill, leaf links, depth).
    bool verify(std::string& detail) const;

    static bool hasPosting(const PostingList& l, unsigned long long file, unsigned long long line);

private:
    BNode* newNode(bool leaf);
    void freeNode(BNode* n);   // frees the node's arrays and the node
    void freeRec(BNode* n);
    void insertRec(BNode* node, const std::string& key, unsigned long long file, unsigned long long line,
                   std::string& upKey, BNode*& newRight);
    void deleteRec(BNode* node, const std::string& key);
    void fixChild(BNode* parent, int i);
    void mergeKids(BNode* parent, int j);
    void refreshSeparators(BNode* node);
    static const std::string& minKey(BNode* n);
    int minLeafKeys() const { return m_ / 2; }            // ceil((m-1)/2)
    int minKids() const { return (m_ + 1) / 2; }          // ceil(m/2)
    bool underflow(BNode* n) const {
        return n->leaf ? n->n < minLeafKeys() : n->n + 1 < minKids();
    }
    bool canLend(BNode* n) const {
        return n->leaf ? n->n > minLeafKeys() : n->n + 1 > minKids();
    }
    int childIndex(BNode* node, const std::string& key) const;
    bool verifyRec(BNode* n, int depth, int& leafDepth, const std::string* lo,
                   const std::string* hi, bool isRoot, std::string& detail) const;

    BNode* root_;
    int m_;
};

#endif
