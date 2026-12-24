#pragma once

#include <algorithm>
#include <cmath>

namespace c1202
{
// En dessous de ce seuil un départ est considéré comme fermé (gain nul).
inline constexpr float kOffDb = -80.0f;

inline float dbToGain (float db, float offDb = kOffDb) noexcept
{
    return db <= offDb ? 0.0f : std::pow (10.0f, db * 0.05f);
}

inline float gainToDb (float gain, float floorDb = -100.0f) noexcept
{
    return gain > 0.0f ? std::max (floorDb, 20.0f * std::log10 (gain)) : floorDb;
}
} // namespace c1202
