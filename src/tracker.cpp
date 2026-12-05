// tracker.cpp - allocation tracker (Section 5.12).
// Every allocation in the program, including those made inside std::string,
// goes through these global operator new / operator delete overrides.
// Each block carries a small header recording whether it was allocated while
// tracking was on, so blocks made by the C++ runtime before main() starts are
// never counted as leaks.
#include <cstdlib>
#include <new>
#include "tracker.h"

static bool g_tracking = false;
static unsigned long long g_made = 0;
static unsigned long long g_freed = 0;

static const std::size_t HEADER = 16;            // keeps 16-byte alignment
static const unsigned int TAG_TRACKED = 0x7A11u;
static const unsigned int TAG_UNTRACKED = 0x0B0Bu;

static void* allocate(std::size_t size) {
    unsigned char* raw = static_cast<unsigned char*>(std::malloc(size + HEADER));
    if (!raw) throw std::bad_alloc();
    unsigned int* tag = reinterpret_cast<unsigned int*>(raw);
    if (g_tracking) {
        *tag = TAG_TRACKED;
        ++g_made;
    } else {
        *tag = TAG_UNTRACKED;
    }
    return raw + HEADER;
}

static void release(void* p) {
    if (!p) return;
    unsigned char* raw = static_cast<unsigned char*>(p) - HEADER;
    if (*reinterpret_cast<unsigned int*>(raw) == TAG_TRACKED) ++g_freed;
    std::free(raw);
}

#if defined(__cpp_aligned_new)
// Over-aligned allocations: the block is padded so the header still sits
// right in front of the aligned pointer.
static void* allocateAligned(std::size_t size, std::size_t align) {
    if (align < HEADER) align = HEADER;
    unsigned char* raw = static_cast<unsigned char*>(std::malloc(size + align + HEADER + sizeof(void*)));
    if (!raw) throw std::bad_alloc();
    std::size_t addr = reinterpret_cast<std::size_t>(raw) + HEADER + sizeof(void*);
    addr = (addr + align - 1) & ~(align - 1);
    unsigned char* user = reinterpret_cast<unsigned char*>(addr);
    reinterpret_cast<void**>(user - HEADER)[1] = raw;  // remember the real block
    unsigned int* tag = reinterpret_cast<unsigned int*>(user - HEADER);
    if (g_tracking) {
        *tag = TAG_TRACKED;
        ++g_made;
    } else {
        *tag = TAG_UNTRACKED;
    }
    return user;
}

static void releaseAligned(void* p) {
    if (!p) return;
    unsigned char* user = static_cast<unsigned char*>(p);
    if (*reinterpret_cast<unsigned int*>(user - HEADER) == TAG_TRACKED) ++g_freed;
    std::free(reinterpret_cast<void**>(user - HEADER)[1]);
}
#endif

void trackerStart() { g_tracking = true; }
void trackerStop() { g_tracking = false; }
unsigned long long trackerMade() { return g_made; }
unsigned long long trackerFreed() { return g_freed; }

void* operator new(std::size_t size) { return allocate(size); }
void* operator new[](std::size_t size) { return allocate(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try { return allocate(size); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    try { return allocate(size); } catch (...) { return nullptr; }
}
void operator delete(void* p) noexcept { release(p); }
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, std::size_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t) noexcept { release(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p); }

// Aligned forms exist only where the compiler supports C++17 aligned new
// (older MinGW builds do not declare std::align_val_t).
#if defined(__cpp_aligned_new)
void* operator new(std::size_t size, std::align_val_t al) {
    return allocateAligned(size, static_cast<std::size_t>(al));
}
void* operator new[](std::size_t size, std::align_val_t al) {
    return allocateAligned(size, static_cast<std::size_t>(al));
}
void operator delete(void* p, std::align_val_t) noexcept { releaseAligned(p); }
void operator delete[](void* p, std::align_val_t) noexcept { releaseAligned(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { releaseAligned(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { releaseAligned(p); }
#endif
