// unit_tests.cpp - unit tests for the hand-written foundations, built from
// the worked examples of the specification (Sections 5.1, 5.3.1, 5.7.1, 5.10).
// Build and run:  make unit
#include <iostream>
#include <string>
#include "../src/ds.h"
#include "../src/linetree.h"
#include "../src/bptree.h"
#include "../src/bloom.h"

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) ++g_pass;                                                      \
        else {                                                                   \
            ++g_fail;                                                            \
            std::cout << "FAIL line " << __LINE__ << ": " #cond << "\n";         \
        }                                                                        \
    } while (0)

static std::string keysOf(BNode* n) {
    std::string s = "[";
    for (int i = 0; i < n->n; ++i) s += (i ? " " : "") + n->keys[i];
    return s + "]";
}

static void testDynArray() {
    DynArray<std::string> a;
    a.push("a"); a.push("b"); a.push("c"); a.push("d");
    CHECK(a.size() == 4 && a.capacity() == 4);
    a.push("e");  // full: capacity doubles to 8, items copied
    CHECK(a.capacity() == 8 && a.size() == 5 && a[4] == "e" && a[0] == "a");
    a.removeAt(1);
    CHECK(a.size() == 4 && a[1] == "c");
    a.insertAt(0, "z");
    CHECK(a[0] == "z" && a[1] == "a");
}

static void testRingQueue() {
    // Reach: capacity 4, head = 2, front-to-back op1 op2 op3 op4.
    RingQueue<std::string> q;
    q.push("x"); q.push("y"); q.push("op1"); q.push("op2");
    q.pop(); q.pop();          // head is now 2
    q.push("op3"); q.push("op4");  // wrap into slots 0 and 1
    CHECK(q.size() == 4 && q.get(0) == "op1" && q.get(3) == "op4");
    q.push("op5");  // full: grow to 8, copied front-to-back
    CHECK(q.size() == 5);
    CHECK(q.get(0) == "op1" && q.get(1) == "op2" && q.get(2) == "op3" && q.get(3) == "op4" &&
          q.get(4) == "op5");
    CHECK(q.pop() == "op1" && q.size() == 4);
}

static void testStack() {
    // view c4: push c4, c2, c1; pop gives oldest first.
    Stack<std::string> s;
    s.push("c4"); s.push("c2"); s.push("c1");
    CHECK(s.pop() == "c1" && s.pop() == "c2" && s.pop() == "c4" && s.empty());
}

static void testHashMap() {
    CHECK(hashOf((unsigned long long)1) == 2654435761u);
    CHECK(hashOf((unsigned long long)9) == 2415085369u);
    CHECK(hashOf((unsigned long long)2) == 1013904226u);
    CHECK(hashOf((unsigned long long)10) == 774553834u);
    HashMap<unsigned long long, int> m;  // 8 buckets
    unsigned long long ids[] = {1, 2, 3, 4, 5, 9};
    for (unsigned long long id : ids) m.put(id, (int)id);
    CHECK(m.size() == 6 && m.bucketCount() == 8);  // 6/8 = 0.75: no rehash yet
    m.put(10, 10);                                   // 7/8 > 0.75: grow to 16
    CHECK(m.bucketCount() == 16 && m.size() == 7);
    CHECK(*m.find(9) == 9 && *m.find(10) == 10 && !m.find(6));
    CHECK(m.remove(9) && !m.contains(9) && m.size() == 6);
    // FNV-1a of "a" is 0xe40c292c.
    CHECK(fnv1a("a") == 0xe40c292cu);
    HashSet<std::string> set;
    set.add("spam"); set.add("spam");
    CHECK(set.size() == 1 && set.contains("spam"));
}

static void testMinHeap() {
    auto less = [](double a, double b) { return a < b; };
    BoundedMinHeap<double, decltype(less)> h(3, less);
    double xs[] = {0.10, 0.71, 0.05, 0.40, 0.92};
    for (double x : xs) h.offer(x);
    CHECK(h.size() == 3 && h.peek() == 0.40);
    CHECK(h.popMin() == 0.40 && h.popMin() == 0.71 && h.popMin() == 0.92);
}

static void testStableSort() {
    // creation order: notes.txt, draft.txt, data.csv, todo.md; sort by extension
    DynArray<std::string> a;
    a.push("notes.txt"); a.push("draft.txt"); a.push("data.csv"); a.push("todo.md");
    auto ext = [](const std::string& s) { return s.substr(s.rfind('.') + 1); };
    stableSort(a, [&](const std::string& x, const std::string& y) { return ciCompare(ext(x), ext(y)) < 0; });
    CHECK(a[0] == "data.csv" && a[1] == "todo.md" && a[2] == "notes.txt" && a[3] == "draft.txt");
    // descending reverses the comparison, so ties still keep their order
    stableSort(a, [&](const std::string& x, const std::string& y) { return ciCompare(ext(y), ext(x)) < 0; });
    CHECK(a[0] == "notes.txt" && a[1] == "draft.txt" && a[2] == "todo.md" && a[3] == "data.csv");
    CHECK(ciCompare("Notes.txt", "notes.txt") == 0 && ciCompare("apple", "Banana") < 0);
}

static void testAvl() {
    std::string why;
    // A, B, C added one after another: rotate left at A, B becomes the root.
    DocText t;
    t.insertLine(1, 0, "A", "x");
    t.insertLine(2, 1, "B", "x");
    t.insertLine(3, 2, "C", "x");
    CHECK(t.tree.root()->text == "B" && t.tree.root()->size == 3);
    CHECK(t.tree.select(3)->text == "C" && t.tree.rank(t.find(3)) == 3);
    CHECK(t.tree.verify(why));

    // A then C, then insert B at line 2: right-left double rotation.
    DocText u;
    u.insertLine(1, 0, "A", "x");
    u.insertLine(3, 1, "C", "x");
    u.insertLine(2, 1, "B", "x");  // anchor A has a right child: left child of C
    CHECK(u.tree.root()->text == "B" && u.tree.root()->left->text == "A" &&
          u.tree.root()->right->text == "C");
    CHECK(u.tree.root()->size == 3 && u.tree.root()->left->size == 1);
    CHECK(u.tree.verify(why));

    // Lines A..E, delete E: single right rotation at D, sizes all the way up.
    DocText v;
    v.insertLine(1, 0, "A", "x");
    for (unsigned long long i = 2; i <= 5; ++i) v.insertLine(i, i - 1, std::string(1, (char)('A' + i - 1)), "x");
    CHECK(v.tree.root()->text == "B");  // shape after inserts
    v.eraseLine(5);
    CHECK(v.tree.verify(why) && v.lines() == 4);
    CHECK(v.tree.select(4)->text == "D");

    // Insert at the top (anchor 0) and erase a node with two children.
    DocText w;
    for (unsigned long long i = 1; i <= 50; ++i) w.insertLine(i, 0, "L" + std::to_string(i), "x");
    CHECK(w.tree.select(1)->id == 50 && w.tree.select(50)->id == 1);
    w.eraseLine(w.tree.root()->id);
    CHECK(w.tree.verify(why) && w.lines() == 49);
    for (int k = 1; k <= 49; ++k) CHECK(w.tree.rank(w.tree.select(k)) == k);

    // Deep copy keeps shape and LineIDs.
    DocText c;
    c.copyFrom(w);
    CHECK(c.lines() == 49 && c.find(25) && c.find(25) != w.find(25) && c.tree.verify(why));
}

static void testBPlusTree() {
    BPlusTree t(3);  // internal 2-3 children, leaf 1-2 keys
    std::string why;
    t.addPosting("eggs", 1, 1);
    t.addPosting("flour", 1, 1);
    CHECK(t.root()->leaf && keysOf(t.root()) == "[eggs flour]");
    t.addPosting("honey", 1, 2);  // leaf split, copy up "flour"
    CHECK(!t.root()->leaf && keysOf(t.root()) == "[flour]");
    t.addPosting("milk", 1, 3);   // copy up "honey"
    CHECK(keysOf(t.root()) == "[flour honey]");
    t.addPosting("nuts", 1, 3);   // leaf split copies up "milk", root splits, "honey" moves up
    CHECK(keysOf(t.root()) == "[honey]");
    CHECK(keysOf(t.root()->kids[0]) == "[flour]" && keysOf(t.root()->kids[1]) == "[milk]");
    CHECK(keysOf(t.root()->kids[1]->kids[1]) == "[milk nuts]");
    CHECK(t.verify(why));

    // Delete eggs: leaf merge, then internal merge pulling "honey" down; the
    // tree becomes one level shorter.
    t.removePosting("eggs", 1, 1);
    CHECK(keysOf(t.root()) == "[honey milk]");
    CHECK(keysOf(t.root()->kids[0]) == "[flour]" && keysOf(t.root()->kids[2]) == "[milk nuts]");
    CHECK(t.verify(why));

    // Borrow: root [honey], leaves [eggs flour] [honey]; delete honey.
    BPlusTree b(3);
    b.addPosting("eggs", 1, 1);
    b.addPosting("honey", 1, 1);
    b.addPosting("milk", 1, 1);   // [eggs] [honey milk], root [honey]
    b.addPosting("flour", 1, 1);  // [eggs flour] [honey milk]
    b.removePosting("milk", 1, 1);  // [eggs flour] [honey]
    CHECK(keysOf(b.root()) == "[honey]" && keysOf(b.root()->kids[0]) == "[eggs flour]" &&
          keysOf(b.root()->kids[1]) == "[honey]");
    b.removePosting("honey", 1, 1);  // empty leaf borrows flour from the left
    CHECK(keysOf(b.root()) == "[flour]" && keysOf(b.root()->kids[0]) == "[eggs]" &&
          keysOf(b.root()->kids[1]) == "[flour]");
    CHECK(b.verify(why));
    CHECK(b.lookup("eggs") && b.lookup("flour") && !b.lookup("honey"));

    // Posting lists stay sorted by FileID, then LineID, without duplicates.
    t.addPosting("milk", 2, 1);
    t.addPosting("milk", 1, 9);
    t.addPosting("milk", 1, 9);
    const PostingList* pl = t.lookup("milk");
    CHECK(pl && pl->size() == 3 && (*pl)[0].file == 1 && (*pl)[0].line == 3 && (*pl)[1].line == 9 &&
          (*pl)[2].file == 2);

    // Many keys in and out keep every invariant.
    BPlusTree big(3);
    for (int i = 0; i < 500; ++i) big.addPosting("k" + std::to_string((i * 37) % 500), 1, (unsigned long long)i);
    CHECK(big.verify(why));
    for (int i = 0; i < 500; i += 2) big.deleteKey("k" + std::to_string(i));
    CHECK(big.verify(why));
    CHECK(!big.lookup("k10") && big.lookup("k11"));
    BNode* leaf;
    int idx;
    big.lowerBound("k12", leaf, idx);  // first key >= "k12"
    CHECK(leaf && leaf->keys[idx] == "k121");
}

static void testBloom() {
    // Section 5.10: positions are (h1 + i*h2) mod m.
    CHECK(bloomPos(1000, 37, 0, 64) == 40 && bloomPos(1000, 37, 1, 64) == 13 &&
          bloomPos(1000, 37, 2, 64) == 50);
    BloomFilter f(4096 * 8, 3);
    f.add("maple");
    CHECK(f.test("maple"));
    BloomFilter g(f);  // a new commit starts from a copy of its parent
    g.add("syrup");
    CHECK(g.test("maple") && g.test("syrup"));
    BloomFilter o(4096 * 8, 3);
    o.add("honey");
    o.orWith(g);  // merge commit: OR of both parents
    CHECK(o.test("honey") && o.test("maple") && o.test("syrup"));

    CountingBloom c(16, 2);
    c.add("spam");
    c.add("scam");
    c.remove("spam");
    CHECK(c.test("scam"));  // a plain filter could lose scam here
    CountingBloom s(1, 1);   // every word uses counter 0
    for (int i = 0; i < 16; ++i) s.add("w" + std::to_string(i));
    CHECK(s.counter(0) == 15 && s.saturated() == 1);
    s.remove("w0");
    CHECK(s.counter(0) == 15);  // a saturated counter is never decremented
}

int main() {
    testDynArray();
    testRingQueue();
    testStack();
    testHashMap();
    testMinHeap();
    testStableSort();
    testAvl();
    testBPlusTree();
    testBloom();
    std::cout << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail ? 1 : 0;
}
