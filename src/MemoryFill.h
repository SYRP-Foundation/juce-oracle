// SPDX-License-Identifier: AGPL-3.0-only
// Makes what "uninitialised" memory holds known, so results that depend on it can be found: run the same
// thing under two patterns and compare.
#pragma once

namespace oracle
{
/** While it lives, memory from operator new starts filled with the pattern. On construction it also leaves the
    pattern in freed blocks of many sizes (for code that calls malloc). One at a time, on one thread. */
class MemoryFill
{
public:
    explicit MemoryFill (unsigned char pattern);
    ~MemoryFill();

    MemoryFill (const MemoryFill&) = delete;
    MemoryFill& operator= (const MemoryFill&) = delete;

    /** Writes the pattern over the stack below the caller; call it just before the code under test. */
    void dirtyStack() const;

private:
    unsigned char pattern;
};
} // namespace oracle
