// SPDX-License-Identifier: AGPL-3.0-only
#include "MemoryFill.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#if defined(_MSC_VER)
 #define ORACLE_NOINLINE __declspec (noinline)
#else
 #define ORACLE_NOINLINE __attribute__ ((noinline))
#endif

namespace
{
std::atomic<int> newFill { -1 }; // the byte operator new fills with, or -1 for none

ORACLE_NOINLINE void fillStack (unsigned char pattern)
{
    volatile unsigned char block[128 * 1024];
    for (auto& b : block)
        b = pattern;
}

ORACLE_NOINLINE void fillFreedBlocks (unsigned char pattern)
{
    std::vector<void*> blocks;
    const auto add = [&] (std::size_t size, int count)
    {
        for (int i = 0; i < count; ++i)
            if (auto* p = std::malloc (size))
            {
                std::memset (p, pattern, size);
                blocks.push_back (p);
            }
    };

    for (std::size_t size = 16; size <= 2048; size += 16)
        add (size, 16);
    for (std::size_t size = 4096; size <= 256 * 1024; size *= 2)
        add (size, 4);
    for (auto* p : blocks)
        std::free (p);
}
} // namespace

// The replaceable global forms; the array, nothrow and sized ones call these by default.
void* operator new (std::size_t size)
{
    auto* p = std::malloc (size > 0 ? size : 1);
    if (p == nullptr)
        throw std::bad_alloc();
    if (const auto fill = newFill.load (std::memory_order_relaxed); fill >= 0)
        std::memset (p, fill, size);
    return p;
}

void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

namespace oracle
{
MemoryFill::MemoryFill (unsigned char p) : pattern (p)
{
    fillFreedBlocks (pattern);
    newFill = pattern;
}

MemoryFill::~MemoryFill() { newFill = -1; }

void MemoryFill::dirtyStack() const { fillStack (pattern); }
} // namespace oracle
