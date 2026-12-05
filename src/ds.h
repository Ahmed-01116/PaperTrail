// ds.h - foundation data structures for PaperTrail, all hand-written.
// Dynamic array, ring queue, stack, hash map / hash set, bounded min-heap,
// stable merge sort, and the hash functions fixed by Section 3.3.
// No STL containers or algorithms are used anywhere in the project.
#ifndef PT_DS_H
#define PT_DS_H

#include <string>

// ---------------------------------------------------------------------------
// Hash functions (Section 3.3)
// ---------------------------------------------------------------------------

// Integer keys: hash(id) = (id * 2654435761) mod 2^32.
inline unsigned int hashOf(unsigned long long id) {
    return (unsigned int)(id * 2654435761ULL);  // unsigned wrap keeps the low 32 bits
}

// FNV-1a 32-bit for strings.
inline unsigned int fnv1a(const std::string& s) {
    unsigned int h = 2166136261u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

// djb2 (used as the second Bloom hash).
inline unsigned int djb2(const std::string& s) {
    unsigned int h = 5381u;
    for (unsigned char c : s) h = h * 33u + c;
    return h;
}

inline unsigned int hashOf(const std::string& s) { return fnv1a(s); }

// ---------------------------------------------------------------------------
// DynArray: growable array that doubles its capacity when full.
// push is O(1) amortised.
// ---------------------------------------------------------------------------
template <class T>
class DynArray {
public:
    DynArray() : data_(nullptr), size_(0), cap_(0) {}
    ~DynArray() { delete[] data_; }

    DynArray(const DynArray& o) : data_(nullptr), size_(0), cap_(0) { copyFrom(o); }
    DynArray& operator=(const DynArray& o) {
        if (this != &o) {
            size_ = 0;
            copyFrom(o);
        }
        return *this;
    }

    void push(const T& v) {
        if (size_ == cap_) grow(cap_ == 0 ? 4 : cap_ * 2);
        data_[size_++] = v;
    }
    T popBack() {
        T v = data_[size_ - 1];
        data_[size_ - 1] = T();  // release resources held by the slot
        --size_;
        return v;
    }
    T& operator[](int i) { return data_[i]; }
    const T& operator[](int i) const { return data_[i]; }
    T& get(int i) { return data_[i]; }
    const T& get(int i) const { return data_[i]; }
    T& back() { return data_[size_ - 1]; }
    int size() const { return size_; }
    bool empty() const { return size_ == 0; }
    int capacity() const { return cap_; }

    // Removes every item and gives the memory back.
    void clear() {
        delete[] data_;
        data_ = nullptr;
        size_ = cap_ = 0;
    }

    // Inserts v at index i, shifting later items right (O(n)).
    void insertAt(int i, const T& v) {
        if (size_ == cap_) grow(cap_ == 0 ? 4 : cap_ * 2);
        for (int j = size_; j > i; --j) data_[j] = data_[j - 1];
        data_[i] = v;
        ++size_;
    }
    // Removes the item at index i, keeping the order of the rest (O(n)).
    void removeAt(int i) {
        for (int j = i; j + 1 < size_; ++j) data_[j] = data_[j + 1];
        data_[size_ - 1] = T();
        --size_;
    }
    void swapWith(DynArray& o) {
        T* d = data_; data_ = o.data_; o.data_ = d;
        int s = size_; size_ = o.size_; o.size_ = s;
        int c = cap_; cap_ = o.cap_; o.cap_ = c;
    }

private:
    void grow(int newCap) {
        T* nd = new T[newCap];
        for (int i = 0; i < size_; ++i) nd[i] = data_[i];
        delete[] data_;
        data_ = nd;
        cap_ = newCap;
    }
    void copyFrom(const DynArray& o) {
        if (cap_ < o.size_) {
            delete[] data_;
            data_ = new T[o.size_];
            cap_ = o.size_;
        }
        for (int i = 0; i < o.size_; ++i) data_[i] = o.data_[i];
        size_ = o.size_;
    }

    T* data_;
    int size_;
    int cap_;
};

// ---------------------------------------------------------------------------
// RingQueue: growable, indexable circular buffer. It never overwrites:
// when full it doubles and copies the items in front-to-back order.
// ---------------------------------------------------------------------------
template <class T>
class RingQueue {
public:
    RingQueue() : slots_(nullptr), head_(0), count_(0), cap_(0) {}
    ~RingQueue() { delete[] slots_; }
    RingQueue(const RingQueue&) = delete;
    RingQueue& operator=(const RingQueue&) = delete;

    void push(const T& v) {
        if (count_ == cap_) grow();
        slots_[(head_ + count_) % cap_] = v;
        ++count_;
    }
    T pop() {
        T v = slots_[head_];
        slots_[head_] = T();
        head_ = (head_ + 1) % cap_;
        --count_;
        return v;
    }
    // i-th item counted from the front.
    T& get(int i) { return slots_[(head_ + i) % cap_]; }
    const T& get(int i) const { return slots_[(head_ + i) % cap_]; }
    int size() const { return count_; }
    bool empty() const { return count_ == 0; }
    void clear() {
        delete[] slots_;
        slots_ = nullptr;
        head_ = count_ = cap_ = 0;
    }

private:
    void grow() {
        int nc = cap_ == 0 ? 4 : cap_ * 2;
        T* ns = new T[nc];
        for (int i = 0; i < count_; ++i) ns[i] = slots_[(head_ + i) % cap_];
        delete[] slots_;
        slots_ = ns;
        cap_ = nc;
        head_ = 0;
    }
    T* slots_;
    int head_;
    int count_;
    int cap_;
};

// ---------------------------------------------------------------------------
// Stack: last in, first out, built on DynArray.
// ---------------------------------------------------------------------------
template <class T>
class Stack {
public:
    void push(const T& v) { a_.push(v); }
    T pop() { return a_.popBack(); }
    T& top() { return a_.back(); }
    bool empty() const { return a_.empty(); }
    int size() const { return a_.size(); }
    void clear() { a_.clear(); }

private:
    DynArray<T> a_;
};

// ---------------------------------------------------------------------------
// HashMap: separate chaining. New entries go to the end of their chain.
// When size / buckets > 0.75 after an insert the bucket count doubles and
// every entry is reinserted.
// ---------------------------------------------------------------------------
template <class K, class V>
class HashMap {
    struct Entry {
        K key;
        V val;
        Entry* next;
    };

public:
    explicit HashMap(int initialBuckets = 8)
        : buckets_(nullptr), nb_(initialBuckets), count_(0) {
        buckets_ = new Entry*[nb_];
        for (int i = 0; i < nb_; ++i) buckets_[i] = nullptr;
    }
    ~HashMap() {
        clear();
        delete[] buckets_;
    }
    HashMap(const HashMap&) = delete;
    HashMap& operator=(const HashMap&) = delete;

    int size() const { return count_; }
    int bucketCount() const { return nb_; }

    V* find(const K& key) const {
        Entry* e = buckets_[hashOf(key) % (unsigned int)nb_];
        while (e) {
            if (e->key == key) return &e->val;
            e = e->next;
        }
        return nullptr;
    }
    bool contains(const K& key) const { return find(key) != nullptr; }

    // Inserts or updates.
    void put(const K& key, const V& val) {
        unsigned int b = hashOf(key) % (unsigned int)nb_;
        Entry** link = &buckets_[b];
        while (*link) {
            if ((*link)->key == key) {
                (*link)->val = val;
                return;
            }
            link = &(*link)->next;
        }
        Entry* e = new Entry;
        e->key = key;
        e->val = val;
        e->next = nullptr;
        *link = e;  // end of the chain
        ++count_;
        if ((long long)count_ * 4 > (long long)nb_ * 3) rehash(nb_ * 2);
    }

    bool remove(const K& key) {
        unsigned int b = hashOf(key) % (unsigned int)nb_;
        Entry** link = &buckets_[b];
        while (*link) {
            if ((*link)->key == key) {
                Entry* dead = *link;
                *link = dead->next;
                delete dead;
                --count_;
                return true;
            }
            link = &(*link)->next;
        }
        return false;
    }

    void clear() {
        for (int i = 0; i < nb_; ++i) {
            Entry* e = buckets_[i];
            while (e) {
                Entry* n = e->next;
                delete e;
                e = n;
            }
            buckets_[i] = nullptr;
        }
        count_ = 0;
    }

    // Visits every entry (bucket order, then chain order).
    template <class F>
    void forEach(F f) const {
        for (int i = 0; i < nb_; ++i)
            for (Entry* e = buckets_[i]; e; e = e->next) f(e->key, e->val);
    }

    // Exchanges contents in O(1) (merge swaps its working copy in).
    void swapWith(HashMap& o) {
        Entry** b = buckets_; buckets_ = o.buckets_; o.buckets_ = b;
        int x = nb_; nb_ = o.nb_; o.nb_ = x;
        x = count_; count_ = o.count_; o.count_ = x;
    }

    // Exact-set helpers (HashMap<K,char> used as a set).
    void add(const K& key) {
        if (!contains(key)) put(key, V());
    }

private:
    void rehash(int newCount) {
        Entry** old = buckets_;
        int oldCount = nb_;
        buckets_ = new Entry*[newCount];
        nb_ = newCount;
        for (int i = 0; i < nb_; ++i) buckets_[i] = nullptr;
        for (int i = 0; i < oldCount; ++i) {
            Entry* e = old[i];
            while (e) {
                Entry* n = e->next;
                e->next = nullptr;
                Entry** link = &buckets_[hashOf(e->key) % (unsigned int)nb_];
                while (*link) link = &(*link)->next;
                *link = e;  // reinsert at the end of the new chain
                e = n;
            }
        }
        delete[] old;
    }

    Entry** buckets_;
    int nb_;
    int count_;
};

template <class K>
using HashSet = HashMap<K, char>;

// ---------------------------------------------------------------------------
// BoundedMinHeap: keeps the k largest items seen; the root is the smallest.
// Less(a, b) is "a is smaller than b".
// ---------------------------------------------------------------------------
template <class T, class Less>
class BoundedMinHeap {
public:
    BoundedMinHeap(int k, Less less) : k_(k), less_(less) {}

    void offer(const T& v) {
        if (k_ <= 0) return;
        if (a_.size() < k_) {
            a_.push(v);
            siftUp(a_.size() - 1);
        } else if (less_(a_[0], v)) {  // strictly better than the root
            a_[0] = v;
            siftDown(0);
        }
    }
    int size() const { return a_.size(); }
    const T& peek() const { return a_[0]; }
    T popMin() {
        T top = a_[0];
        a_[0] = a_.back();
        a_.popBack();
        if (!a_.empty()) siftDown(0);
        return top;
    }
    const T& at(int i) const { return a_[i]; }

private:
    void siftUp(int i) {
        while (i > 0) {
            int p = (i - 1) / 2;
            if (!less_(a_[i], a_[p])) break;
            T t = a_[i]; a_[i] = a_[p]; a_[p] = t;
            i = p;
        }
    }
    void siftDown(int i) {
        int n = a_.size();
        while (true) {
            int l = 2 * i + 1, r = l + 1, m = i;
            if (l < n && less_(a_[l], a_[m])) m = l;
            if (r < n && less_(a_[r], a_[m])) m = r;
            if (m == i) break;
            T t = a_[i]; a_[i] = a_[m]; a_[m] = t;
            i = m;
        }
    }
    DynArray<T> a_;
    int k_;
    Less less_;
};

// ---------------------------------------------------------------------------
// Stable merge sort. Equal items keep their previous order because on a tie
// the left half is taken first. For descending order the caller passes a
// reversed comparison (less(b, a)), never a reversed list.
// ---------------------------------------------------------------------------
template <class T, class Less>
void mergeSortRange(DynArray<T>& a, T* tmp, int lo, int hi, Less& less) {
    if (hi - lo < 2) return;
    int mid = lo + (hi - lo) / 2;
    mergeSortRange(a, tmp, lo, mid, less);
    mergeSortRange(a, tmp, mid, hi, less);
    int i = lo, j = mid, k = lo;
    while (i < mid && j < hi) {
        if (less(a[j], a[i])) tmp[k++] = a[j++];  // only strictly smaller jumps ahead
        else tmp[k++] = a[i++];
    }
    while (i < mid) tmp[k++] = a[i++];
    while (j < hi) tmp[k++] = a[j++];
    for (int x = lo; x < hi; ++x) a[x] = tmp[x];
}

template <class T, class Less>
void stableSort(DynArray<T>& a, Less less) {
    int n = a.size();
    if (n < 2) return;
    T* tmp = new T[n];
    mergeSortRange(a, tmp, 0, n, less);
    delete[] tmp;
}

// Case-insensitive comparison of two names: <0, 0, >0.
inline int ciCompare(const std::string& a, const std::string& b) {
    size_t n = a.size() < b.size() ? a.size() : b.size();
    for (size_t i = 0; i < n; ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return (unsigned char)x < (unsigned char)y ? -1 : 1;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

#endif
