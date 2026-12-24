// Loi des faders. La course reprend celle des gains de Voicemeeter (-60..+12 dB) afin que la
// synchronisation bidirectionnelle soit exacte et que les scènes soient portables entre OS.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace c1202
{
inline constexpr float kFaderMinDb = -60.0f;
inline constexpr float kFaderMaxDb = 12.0f;

namespace detail
{
struct TaperPoint { float position, db; };

// Course dilatée autour de 0 dB, comme sur un fader de console.
inline constexpr std::array<TaperPoint, 8> kTaper {{
    { 0.00f, -60.0f }, { 0.08f, -50.0f }, { 0.18f, -40.0f }, { 0.30f, -30.0f },
    { 0.43f, -20.0f }, { 0.58f, -10.0f }, { 0.76f, 0.0f },   { 1.00f, 12.0f }
}};
} // namespace detail

inline float faderPositionToDb (float position) noexcept
{
    const auto p = std::clamp (position, 0.0f, 1.0f);
    for (std::size_t i = 1; i < detail::kTaper.size(); ++i)
    {
        const auto a = detail::kTaper[i - 1], b = detail::kTaper[i];
        if (p <= b.position)
            return a.db + (b.db - a.db) * (p - a.position) / (b.position - a.position);
    }
    return kFaderMaxDb;
}

inline float faderDbToPosition (float db) noexcept
{
    const auto d = std::clamp (db, kFaderMinDb, kFaderMaxDb);
    for (std::size_t i = 1; i < detail::kTaper.size(); ++i)
    {
        const auto a = detail::kTaper[i - 1], b = detail::kTaper[i];
        if (d <= b.db)
            return a.position + (b.position - a.position) * (d - a.db) / (b.db - a.db);
    }
    return 1.0f;
}
} // namespace c1202
