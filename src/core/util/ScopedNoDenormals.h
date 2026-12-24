// Désactive les nombres dénormaux pendant un callback : les queues de réverbe y tombent vite et
// peuvent multiplier la charge CPU par dix ou plus.
#pragma once

#include <cstdint>

#if defined(__SSE__) || defined(_M_X64) || defined(__x86_64__)
 #include <xmmintrin.h>
 #define C1202_HAS_MXCSR 1
#endif

namespace c1202
{
class ScopedNoDenormals
{
public:
#if C1202_HAS_MXCSR
    ScopedNoDenormals() noexcept : saved (_mm_getcsr()) { _mm_setcsr (saved | 0x8040u); } // FTZ | DAZ
    ~ScopedNoDenormals() noexcept { _mm_setcsr (saved); }

private:
    unsigned int saved;
#elif defined(__aarch64__) && ! defined(_MSC_VER)
    ScopedNoDenormals() noexcept
    {
        asm volatile ("mrs %0, fpcr" : "=r" (saved));
        asm volatile ("msr fpcr, %0" : : "r" (saved | (std::uint64_t { 1 } << 24)));
    }
    ~ScopedNoDenormals() noexcept { asm volatile ("msr fpcr, %0" : : "r" (saved)); }

private:
    std::uint64_t saved;
#else
    ScopedNoDenormals() noexcept = default;
#endif

public:
    ScopedNoDenormals (const ScopedNoDenormals&) = delete;
    ScopedNoDenormals& operator= (const ScopedNoDenormals&) = delete;
};
} // namespace c1202
