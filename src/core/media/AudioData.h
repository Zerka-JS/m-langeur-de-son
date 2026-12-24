// Fichier audio décodé, entièrement en mémoire : la lecture ne dépend jamais du disque, ni pendant un
// set, ni pendant un mixage. Immuable une fois construit, donc partagé sans verrou entre threads.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace c1202
{
struct AudioData
{
    double sampleRate = 48000.0;
    std::array<std::vector<float>, 2> channels; // le second reste vide si le fichier est mono

    bool isStereo() const noexcept { return ! channels[1].empty(); }
    std::int64_t length() const noexcept { return (std::int64_t) channels[0].size(); }
    double seconds() const noexcept { return (double) length() / sampleRate; }
    const float* side (std::size_t s) const noexcept { return channels[isStereo() ? s : 0].data(); }
};
} // namespace c1202
