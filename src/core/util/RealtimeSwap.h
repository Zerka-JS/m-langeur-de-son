// Échanges sans verrou entre le thread de messages et le thread audio.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <type_traits>

namespace c1202
{
// Transfert d'un objet alloué (ex. le plan d'un rack) vers le thread audio.
// Le thread audio n'alloue ni ne libère jamais : l'ancien objet lui est « rendu » puis détruit
// par le thread de messages dans collect().
template <typename T>
class RealtimeSwap
{
public:
    RealtimeSwap() = default;
    RealtimeSwap (const RealtimeSwap&) = delete;
    RealtimeSwap& operator= (const RealtimeSwap&) = delete;

    ~RealtimeSwap()
    {
        delete pending.exchange (nullptr);
        delete retired.exchange (nullptr);
        delete current;
    }

    // Thread de messages.
    void publish (std::unique_ptr<T> next)
    {
        collect();
        // Un objet encore en attente n'a jamais été vu par le thread audio : on peut le détruire.
        delete pending.exchange (next.release(), std::memory_order_acq_rel);
    }

    // Thread de messages, à appeler périodiquement.
    void collect() { delete retired.exchange (nullptr, std::memory_order_acq_rel); }

    // Thread audio, une fois par bloc. Peut renvoyer nullptr avant la première publication.
    T* acquire() noexcept
    {
        if (retired.load (std::memory_order_acquire) == nullptr)
            if (auto* next = pending.exchange (nullptr, std::memory_order_acq_rel))
            {
                retired.store (current, std::memory_order_release);
                current = next;
            }
        return current;
    }

private:
    std::atomic<T*> pending { nullptr }, retired { nullptr };
    T* current = nullptr; // n'appartient qu'au thread audio
};

// Dernière valeur d'une structure copiable : un écrivain, un lecteur, jamais d'attente.
template <typename T>
class TripleBuffer
{
    static_assert (std::is_trivially_copyable_v<T>);

public:
    // Écrivain unique.
    void write (const T& value) noexcept
    {
        slots[back] = value;
        back = shared.exchange (static_cast<std::uint8_t> (back | kFresh), std::memory_order_acq_rel) & kIndexMask;
    }

    // Lecteur unique.
    const T& read() noexcept
    {
        if ((shared.load (std::memory_order_acquire) & kFresh) != 0)
            front = shared.exchange (front, std::memory_order_acq_rel) & kIndexMask;
        return slots[front];
    }

private:
    static constexpr std::uint8_t kFresh = 4, kIndexMask = 3;
    std::array<T, 3> slots {};
    std::uint8_t back = 0, front = 1;
    std::atomic<std::uint8_t> shared { 2 };
};
} // namespace c1202
