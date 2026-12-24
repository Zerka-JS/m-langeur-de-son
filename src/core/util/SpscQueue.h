// File sans verrou : un seul écrivain, un seul lecteur. Pleine, elle refuse au lieu d'attendre.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

namespace c1202
{
template <typename T>
class SpscQueue
{
public:
    explicit SpscQueue (std::size_t minimumCapacity)
    {
        std::size_t size = 1;
        while (size < minimumCapacity)
            size <<= 1;
        items.resize (size);
    }

    // --- Écrivain ---
    bool push (const T& item) noexcept
    {
        return pushAll (1, [&item] (std::size_t) -> const T& { return item; });
    }
    // Tout ou rien : `make (i)` fournit l'élément i.
    template <typename Make> bool pushAll (std::size_t count, Make&& make) noexcept
    {
        const auto w = writePos.load (std::memory_order_relaxed);
        if (count > items.size() - (w - readPos.load (std::memory_order_acquire)))
            return false;
        for (std::size_t i = 0; i < count; ++i)
            items[(w + i) & (items.size() - 1)] = make (i);
        writePos.store (w + count, std::memory_order_release);
        return true;
    }

    // --- Lecteur ---
    bool pop (T& out) noexcept { return popSome (&out, 1) == 1; }
    std::size_t popSome (T* out, std::size_t maximum) noexcept
    {
        const auto r     = readPos.load (std::memory_order_relaxed);
        const auto count = std::min (maximum, writePos.load (std::memory_order_acquire) - r);
        for (std::size_t i = 0; i < count; ++i)
            out[i] = items[(r + i) & (items.size() - 1)];
        readPos.store (r + count, std::memory_order_release);
        return count;
    }

private:
    std::vector<T> items;
    std::atomic<std::size_t> writePos { 0 }, readPos { 0 };
};
} // namespace c1202
