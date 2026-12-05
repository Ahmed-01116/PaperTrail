#include <string>
#include "ds.h"
using namespace std;
//this gives the position of the bit where the 1 is stored in the bloom filter
//unsigend long long is liya chose kiya ha ta ka multiply ka bad overflow na ho
//double hashing ka formula (hi  + i * h2) % m
inline unsigned long long bloomPos(unsigned int h1, unsigned int h2, int i, unsigned long long m) {
    return ((unsigned long long)h1 + (unsigned long long)i * (unsigned long long)h2) % m;
}

// Plain Bloom filter over m bits.
class BloomFilter {
private:
    unsigned long long m_;
    int k_;
    unsigned char* bits_;
    unsigned long long bytes() const { 
            return (m_ + 7) / 8;
    }
public:
    //m = number of bits and k = number of hashes in the bloom filter
    BloomFilter(unsigned long long m, int k) : m_(m ? m : 1), k_(k), bits_(nullptr) {
        bits_ = new unsigned char[bytes()]; //bytes() = (m + 7 )/ 8
        for (unsigned long long i = 0; i < bytes(); ++i){
                bits_[i] = 0;
                //sab bits ma shuru ma 0 dala gya ha is ka bad hash position ka bit 1 ho ga
        } 
    }
    //Copy Constructor doosra bloom filter ka content ko kro (deep copy)
    BloomFilter(const BloomFilter& o) : m_(o.m_), k_(o.k_), bits_(nullptr) {
        bits_ = new unsigned char[bytes()];
        for (unsigned long long i = 0; i < bytes(); ++i){
                 bits_[i] = o.bits_[i];
        }
    }
    //Assignment operatot ko delete kr dia ha copy constructor ya kaam kra ga
    BloomFilter& operator=(const BloomFilter&) = delete;
    //destuctor memory free karna ka liya
    ~BloomFilter() { 
            delete[] bits_;
    }

    /*ya word ko do hash functions ma bhej ka us ki do hash values nikalta ha,
    h1 ki value or h2 ki value store karta ha. h2 ko | 1 sa odd bana dia
    jata ha ta ka word ki k positions aapas ma repeat na hon or poora array ma alag alag jagah
    bit 1 ho. phir loop ma k times double hashing sa position nikalti ha or
    har position ki bit ko 1 kar dia jata ha*/

    void add(const string& s) {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k_; ++i) {
            unsigned long long p = bloomPos(h1, h2, i, m_);
            bits_[p >> 3] |= (unsigned char)(1u << (p & 7));
        }
        //p >> 3 right shift  = p / 8 kon si byte ma bit 1 karna ha
        //p & 7  = p % 8 kon s abit 1 karna ha
        /*1 << (p & 7) 1 ko left shift krta ha ta ka bit 1 karna ha us ki 
        position ma 1 ho or baqi 0 ho*/
    }

    /*test karta ha jo word aya ha funciton ma ya bloom filter ma ha bhi ya nai 
    yani k times filter ma bits 1 ki gai thin ab agar k times hi 1 mila un positions pa 
    to word filter ma shyd ha ha or agar k times 1 bi dfa 0 mila to word filter ma bilkul nai ha
    */

    bool test(const string& s) const {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k_; ++i) {
            unsigned long long p = bloomPos(h1, h2, i, m_);

            if (!(bits_[p >> 3] & (1u << (p & 7))))
                     return false;
        }
        return true;
    }
    // Bitwise OR with a filter of the same size merge commits yani doosra filter ko 
    //content  jo bits ki shakal ma ha us ko is filter am mila do
    void orWith(const BloomFilter& o) {
        for (unsigned long long i = 0; i < bytes() && i < o.bytes(); ++i){
                bits_[i] |= o.bits_[i];
            }
    }
    //Getters
    unsigned long long bits() const {
            return m_;
    }
    int hashes() const {
            return k_; 
    }
};

/*counting bloom filter ka kaam bhi same ha lekin is ma har bit ki jagah ek counter ha
  value 0 sa 15 tak, yani 4 bit jitni, lekin har counter 1 byte ma rakha gaya ha
  add par k counters +1 hota hain or remove par -1, is liya is ma sa word nikala bhi
  ja sakta ha (unblock ka liya), jo saada bloom filter ma mumkin nai.
  counter 15 pa ruk jata ha or 15 wala counter kabhi kam nai hota, warna false negative
  ho sakta ha*/
  
class CountingBloom {
private:
    unsigned long long m_;
    int k_;
    unsigned char* c_;
public:
    CountingBloom(unsigned long long m, int k) : m_(m ? m : 1), k_(k), c_(new unsigned char[m_]) {
        for (unsigned long long i = 0; i < m_; ++i) {
            c_[i] = 0;
        }
    }
    ~CountingBloom() { 
        delete[] c_;
    }
    //Copy constructor and assignment operator deleted ya dono kaam nai ho sakta mana han
    CountingBloom(const CountingBloom&) = delete;
    CountingBloom& operator=(const CountingBloom&) = delete;

    // add string to the filter and increament the counter by 1 not beyond 15
    void add(const string& s) {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k_; ++i) {
            unsigned long long p = bloomPos(h1, h2, i, m_);
            if (c_[p] < 15){ // 15 par ruk jao (saturate)
                 ++c_[p];
            }
        }
    }
    // remove string from the filter and decreament the counter by 1 not below 0
    void remove(const string& s) {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k_; ++i) {
            unsigned long long p = bloomPos(h1, h2, i, m_);
            if (c_[p] > 0 && c_[p] < 15){   
                --c_[p];
            }
        }
    }
    // True when all k counters are above 0 ("probably present").
    //sab counter > 0 shyd word ha filter ma agar koi bji filter ma 0  to word nai ha
    bool test(const string& s) const {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k_; ++i)
            if (c_[bloomPos(h1, h2, i, m_)] == 0){
                return false;
            }
        return true;
    }
    //agr kisi counter ki value 15 ha to iska matlab ha ki wo counter saturated ha
    int saturated() const {
        int n = 0;
        for (unsigned long long i = 0; i < m_; ++i)
            if (c_[i] >= 15) ++n;
        return n;
    }
    //Getters
    unsigned long long size() const {
            return m_;
    }
    int hashes() const { 
            return k_; 
    }
    unsigned char counter(unsigned long long i) const { 
            return c_[i];
    }

};

