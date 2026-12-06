// ds.h - PaperTrail basic data structures
// All structures are written manually. No STL containers or algorithms.

#ifndef PT_DS_H
#define PT_DS_H

#include <string>

// --------------------------------------------------
// HASH FUNCTIONS
// --------------------------------------------------

inline unsigned int hashOf(unsigned long long id)
{
    return (unsigned int)(id * 2654435761ULL);
}

inline unsigned int fnv1a(const std::string &s)
{
    unsigned int hash = 2166136261u;

    for (int i = 0; i < (int)s.size(); i++)
    {
        hash = hash ^ (unsigned char)s[i];
        hash = hash * 16777619u;
    }

    return hash;
}

inline unsigned int djb2(const std::string &s)
{
    unsigned int hash = 5381u;

    for (int i = 0; i < (int)s.size(); i++)
        hash = hash * 33u + (unsigned char)s[i];

    return hash;
}

inline unsigned int hashOf(const std::string &s)
{
    return fnv1a(s);
}

// --------------------------------------------------
// 1. DYNAMIC ARRAY
// --------------------------------------------------

template <class T>
class DynArray
{
private:
    T *data;
    int used;
    int capacityValue;

    void grow(int newCapacity)
    {
        T *newData = new T[newCapacity];

        for (int i = 0; i < used; i++)
            newData[i] = data[i];

        delete[] data;

        data = newData;
        capacityValue = newCapacity;
    }

    void copyFrom(const DynArray &other)
    {
        if (capacityValue < other.used)
        {
            delete[] data;
            capacityValue = other.used;
            data = new T[capacityValue];
        }

        for (int i = 0; i < other.used; i++)
            data[i] = other.data[i];

        used = other.used;
    }

public:
    DynArray()
    {
        data = nullptr;
        used = 0;
        capacityValue = 0;
    }

    ~DynArray()
    {
        delete[] data;
    }

    DynArray(const DynArray &other)
    {
        data = nullptr;
        used = 0;
        capacityValue = 0;
        copyFrom(other);
    }

    DynArray &operator=(const DynArray &other)
    {
        if (this != &other)
            copyFrom(other);

        return *this;
    }

    void push(const T &value)
    {
        if (used == capacityValue)
        {
            if (capacityValue == 0)
                grow(4);
            else
                grow(capacityValue * 2);
        }

        data[used] = value;
        used++;
    }

    T popBack()
    {
        T value = data[used - 1];
        data[used - 1] = T();
        used--;
        return value;
    }

    T &operator[](int index)
    {
        return data[index];
    }

    const T &operator[](int index) const
    {
        return data[index];
    }

    T &get(int index)
    {
        return data[index];
    }

    const T &get(int index) const
    {
        return data[index];
    }

    T &back()
    {
        return data[used - 1];
    }

    int size() const
    {
        return used;
    }

    bool empty() const
    {
        return used == 0;
    }

    int capacity() const
    {
        return capacityValue;
    }

    void clear()
    {
        delete[] data;
        data = nullptr;
        used = 0;
        capacityValue = 0;
    }

    void insertAt(int index, const T &value)
    {
        if (used == capacityValue)
        {
            if (capacityValue == 0)
                grow(4);
            else
                grow(capacityValue * 2);
        }

        for (int i = used; i > index; i--)
            data[i] = data[i - 1];

        data[index] = value;
        used++;
    }

    void removeAt(int index)
    {
        for (int i = index; i < used - 1; i++)
            data[i] = data[i + 1];

        data[used - 1] = T();
        used--;
    }

    void swapWith(DynArray &other)
    {
        T *tempData = data;
        data = other.data;
        other.data = tempData;

        int temp = used;
        used = other.used;
        other.used = temp;

        temp = capacityValue;
        capacityValue = other.capacityValue;
        other.capacityValue = temp;
    }
};

// --------------------------------------------------
// 2. RING QUEUE
// --------------------------------------------------

template <class T>
class RingQueue
{
private:
    T *items;
    int head;
    int used;
    int capacityValue;

    void grow()
    {
        int newCapacity;

        if (capacityValue == 0)
            newCapacity = 4;
        else
            newCapacity = capacityValue * 2;

        T *newItems = new T[newCapacity];

        // Copy items in queue order: front to back.
        for (int i = 0; i < used; i++)
            newItems[i] = items[(head + i) % capacityValue];

        delete[] items;

        items = newItems;
        capacityValue = newCapacity;
        head = 0;
    }

    // Copying is disabled because this class owns a dynamic array.
    RingQueue(const RingQueue &other);
    RingQueue &operator=(const RingQueue &other);

public:
    RingQueue()
    {
        items = nullptr;
        head = 0;
        used = 0;
        capacityValue = 0;
    }

    ~RingQueue()
    {
        delete[] items;
    }

    void push(const T &value)
    {
        if (used == capacityValue)
            grow();

        int position = (head + used) % capacityValue;
        items[position] = value;
        used++;
    }

    T pop()
    {
        T value = items[head];
        items[head] = T();

        head = (head + 1) % capacityValue;
        used--;

        return value;
    }

    T &get(int index)
    {
        return items[(head + index) % capacityValue];
    }

    const T &get(int index) const
    {
        return items[(head + index) % capacityValue];
    }

    int size() const
    {
        return used;
    }

    bool empty() const
    {
        return used == 0;
    }

    void clear()
    {
        delete[] items;
        items = nullptr;
        head = 0;
        used = 0;
        capacityValue = 0;
    }
};

// --------------------------------------------------
// 3. STACK
// --------------------------------------------------

template <class T>
class Stack
{
private:
    DynArray<T> items;

public:
    void push(const T &value)
    {
        items.push(value);
    }

    T pop()
    {
        return items.popBack();
    }

    T &top()
    {
        return items.back();
    }

    bool empty() const
    {
        return items.empty();
    }

    int size() const
    {
        return items.size();
    }

    void clear()
    {
        items.clear();
    }
};

// --------------------------------------------------
// 4. HASH MAP - SEPARATE CHAINING
// --------------------------------------------------

template <class K, class V>
class HashMap
{
private:
    struct Entry
    {
        K key;
        V value;
        Entry *next;
    };

    Entry **buckets;
    int bucketTotal;
    int used;

    // Copying is disabled because this class owns linked-list nodes.
    HashMap(const HashMap &other);
    HashMap &operator=(const HashMap &other);

    void rehash(int newBucketTotal)
    {
        Entry **oldBuckets = buckets;
        int oldTotal = bucketTotal;

        buckets = new Entry *[newBucketTotal];
        bucketTotal = newBucketTotal;

        for (int i = 0; i < bucketTotal; i++)
            buckets[i] = nullptr;

        for (int i = 0; i < oldTotal; i++)
        {
            Entry *current = oldBuckets[i];

            while (current != nullptr)
            {
                Entry *nextEntry = current->next;

                int newIndex = hashOf(current->key) % bucketTotal;
                current->next = nullptr;

                if (buckets[newIndex] == nullptr)
                {
                    buckets[newIndex] = current;
                }
                else
                {
                    Entry *last = buckets[newIndex];

                    while (last->next != nullptr)
                        last = last->next;

                    last->next = current;
                }

                current = nextEntry;
            }
        }

        delete[] oldBuckets;
    }

public:
    explicit HashMap(int startingBuckets = 8)
    {
        buckets = nullptr;
        bucketTotal = startingBuckets;
        used = 0;

        buckets = new Entry *[bucketTotal];

        for (int i = 0; i < bucketTotal; i++)
            buckets[i] = nullptr;
    }

    ~HashMap()
    {
        clear();
        delete[] buckets;
    }

    int size() const
    {
        return used;
    }

    int bucketCount() const
    {
        return bucketTotal;
    }

    V *find(const K &key) const
    {
        int index = hashOf(key) % bucketTotal;
        Entry *current = buckets[index];

        while (current != nullptr)
        {
            if (current->key == key)
                return &current->value;

            current = current->next;
        }

        return nullptr;
    }

    bool contains(const K &key) const
    {
        return find(key) != nullptr;
    }

    void put(const K &key, const V &value)
    {
        int index = hashOf(key) % bucketTotal;
        Entry *current = buckets[index];

        // If key already exists, update its value.
        while (current != nullptr)
        {
            if (current->key == key)
            {
                current->value = value;
                return;
            }

            current = current->next;
        }

        // Add new entry at the end of the chain.
        Entry *newEntry = new Entry;
        newEntry->key = key;
        newEntry->value = value;
        newEntry->next = nullptr;

        if (buckets[index] == nullptr)
        {
            buckets[index] = newEntry;
        }
        else
        {
            current = buckets[index];

            while (current->next != nullptr)
                current = current->next;

            current->next = newEntry;
        }

        used++;

        // Rehash if load factor becomes greater than 0.75.
        if (used * 4 > bucketTotal * 3)
            rehash(bucketTotal * 2);
    }

    bool remove(const K &key)
    {
        int index = hashOf(key) % bucketTotal;

        Entry *current = buckets[index];
        Entry *previous = nullptr;

        while (current != nullptr)
        {
            if (current->key == key)
            {
                if (previous == nullptr)
                    buckets[index] = current->next;
                else
                    previous->next = current->next;

                delete current;
                used--;
                return true;
            }

            previous = current;
            current = current->next;
        }

        return false;
    }

    void clear()
    {
        for (int i = 0; i < bucketTotal; i++)
        {
            Entry *current = buckets[i];

            while (current != nullptr)
            {
                Entry *nextEntry = current->next;
                delete current;
                current = nextEntry;
            }

            buckets[i] = nullptr;
        }

        used = 0;
    }

    template <class F>
    void forEach(F function) const
    {
        for (int i = 0; i < bucketTotal; i++)
        {
            Entry *current = buckets[i];

            while (current != nullptr)
            {
                function(current->key, current->value);
                current = current->next;
            }
        }
    }

    void swapWith(HashMap &other)
    {
        Entry **tempBuckets = buckets;
        buckets = other.buckets;
        other.buckets = tempBuckets;

        int temp = bucketTotal;
        bucketTotal = other.bucketTotal;
        other.bucketTotal = temp;

        temp = used;
        used = other.used;
        other.used = temp;
    }

    void add(const K &key)
    {
        if (!contains(key))
            put(key, V());
    }
};

template <class K>
using HashSet = HashMap<K, char>;

// --------------------------------------------------
// 5. BOUNDED MIN HEAP
// Keeps the k largest values. The smallest kept value
// stays at the root.
// --------------------------------------------------

template <class T, class Less>
class BoundedMinHeap
{
private:
    DynArray<T> items;
    int limit;
    Less less;

    void siftUp(int index)
    {
        while (index > 0)
        {
            int parent = (index - 1) / 2;

            if (!less(items[index], items[parent]))
                break;

            T temp = items[index];
            items[index] = items[parent];
            items[parent] = temp;

            index = parent;
        }
    }

    void siftDown(int index)
    {
        int n = items.size();

        while (true)
        {
            int left = 2 * index + 1;
            int right = left + 1;
            int smallest = index;

            if (left < n && less(items[left], items[smallest]))
                smallest = left;

            if (right < n && less(items[right], items[smallest]))
                smallest = right;

            if (smallest == index)
                break;

            T temp = items[index];
            items[index] = items[smallest];
            items[smallest] = temp;

            index = smallest;
        }
    }

public:
    BoundedMinHeap(int k, Less comparison)
    {
        limit = k;
        less = comparison;
    }

    void offer(const T &value)
    {
        if (limit <= 0)
            return;

        if (items.size() < limit)
        {
            items.push(value);
            siftUp(items.size() - 1);
        }
        else if (less(items[0], value))
        {
            items[0] = value;
            siftDown(0);
        }
    }

    int size() const
    {
        return items.size();
    }

    const T &peek() const
    {
        return items[0];
    }

    T popMin()
    {
        T smallest = items[0];

        items[0] = items.back();
        items.popBack();

        if (!items.empty())
            siftDown(0);

        return smallest;
    }

    const T &at(int index) const
    {
        return items[index];
    }
};

// --------------------------------------------------
// 6. STABLE MERGE SORT
// Equal values keep their original order.
// --------------------------------------------------

template <class T, class Less>
void mergeSortRange(DynArray<T> &items, T *temp,
                    int start, int end, Less &less)
{
    if (end - start < 2)
        return;

    int middle = (start + end) / 2;

    mergeSortRange(items, temp, start, middle, less);
    mergeSortRange(items, temp, middle, end, less);

    int left = start;
    int right = middle;
    int write = start;

    while (left < middle && right < end)
    {
        // On equal values, take from the left side first.
        if (less(items[right], items[left]))
        {
            temp[write] = items[right];
            right++;
        }
        else
        {
            temp[write] = items[left];
            left++;
        }

        write++;
    }

    while (left < middle)
    {
        temp[write] = items[left];
        left++;
        write++;
    }

    while (right < end)
    {
        temp[write] = items[right];
        right++;
        write++;
    }

    for (int i = start; i < end; i++)
        items[i] = temp[i];
}

template <class T, class Less>
void stableSort(DynArray<T> &items, Less less)
{
    int n = items.size();

    if (n < 2)
        return;

    T *temp = new T[n];

    mergeSortRange(items, temp, 0, n, less);

    delete[] temp;
}

// --------------------------------------------------
// CASE-INSENSITIVE STRING COMPARISON
// --------------------------------------------------

inline int ciCompare(const std::string &a, const std::string &b)
{
    int commonLength;

    if (a.size() < b.size())
        commonLength = (int)a.size();
    else
        commonLength = (int)b.size();

    for (int i = 0; i < commonLength; i++)
    {
        char x = a[i];
        char y = b[i];

        if (x >= 'A' && x <= 'Z')
            x = x - 'A' + 'a';

        if (y >= 'A' && y <= 'Z')
            y = y - 'A' + 'a';

        if (x < y)
            return -1;

        if (x > y)
            return 1;
    }

    if (a.size() == b.size())
        return 0;

    if (a.size() < b.size())
        return -1;

    return 1;
}

#endif