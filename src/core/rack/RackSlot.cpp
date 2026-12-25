#include "RackSlot.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace c1202
{
RackSlot::RackSlot (std::shared_ptr<IRackEffect> effectToHost) : hosted (std::move (effectToHost)) {}

void RackSlot::prepare (double sampleRate, int maxBlockSize)
{
    rate     = sampleRate;
    maxBlock = maxBlockSize;
    overloadedSamples = 0;
    load.store (0.0f);
    hosted->prepare (sampleRate, maxBlockSize);
    wet.prepare (sampleRate);
    wet.snap (bypassed.load() ? 0.0f : wetTarget.load());
    for (int ch = 0; ch < 2; ++ch)
    {
        dryDelay[ch].prepare (kMaxCompensatedLatency);
        dry[ch].assign ((size_t) maxBlockSize, 0.0f);
    }
}

void RackSlot::setBypass (bool shouldBypass) noexcept
{
    bypassed.store (shouldBypass);
    if (! shouldBypass)
        clearFault(); // réactiver un slot vaut acquittement
}

void RackSlot::setWet (float value) noexcept { wetTarget.store (std::clamp (value, 0.0f, 1.0f)); }

int RackSlot::latencySamples() const noexcept
{
    // Un slot en bypass conserve sa latence : la compensation ne bouge pas quand on compare A/B.
    return std::clamp (hosted->latencySamples(), 0, kMaxCompensatedLatency);
}

void RackSlot::process (float* const* stereo, int numSamples) noexcept
{
    if (numSamples > maxBlock)
        return;

    const int latency = latencySamples();
    for (int ch = 0; ch < 2; ++ch)
    {
        std::copy_n (stereo[ch], numSamples, dry[ch].data());
        dryDelay[ch].process (dry[ch].data(), numSamples, latency);
    }

    const bool active = ! bypassed.load (std::memory_order_relaxed) && faultFlag.load (std::memory_order_relaxed) == SlotFault::none;
    wet.setTarget (active ? wetTarget.load (std::memory_order_relaxed) : 0.0f);

    if (! active && ! wet.isSmoothing())
    {
        // Bypass établi : l'effet n'est plus appelé et ne consomme plus rien.
        for (int ch = 0; ch < 2; ++ch)
            std::copy_n (dry[ch].data(), numSamples, stereo[ch]);
        load.store (0.0f, std::memory_order_relaxed);
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    hosted->process (stereo, numSamples);
    measure (std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count(), numSamples);

    // Un seul NaN contaminerait tous les bus en aval, y compris les filtres récursifs.
    bool finite = true;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < numSamples; ++i)
            finite = finite && std::isfinite (stereo[ch][i]);
    if (! finite)
    {
        faultFlag.store (SlotFault::invalidOutput);
        for (int ch = 0; ch < 2; ++ch)
            std::copy_n (dry[ch].data(), numSamples, stereo[ch]);
        wet.snap (0.0f);
        return;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float w = wet.next();
        stereo[0][i] = dry[0][(size_t) i] + (stereo[0][i] - dry[0][(size_t) i]) * w;
        stereo[1][i] = dry[1][(size_t) i] + (stereo[1][i] - dry[1][(size_t) i]) * w;
    }
}

void RackSlot::measure (double seconds, int numSamples) noexcept
{
    const auto instant  = static_cast<float> (seconds * rate / numSamples);
    const float previous = load.load (std::memory_order_relaxed);
    // Constante de temps d'environ 200 ms, quelle que soit la taille des blocs.
    const float k = std::min (1.0f, static_cast<float> (numSamples / (0.2 * rate)));
    const float smoothed = previous + (instant - previous) * k;
    load.store (smoothed, std::memory_order_relaxed);

    const float limit = cpuLimit.load (std::memory_order_relaxed);
    overloadedSamples = (limit > 0.0f && smoothed > limit) ? overloadedSamples + numSamples : 0;
    if (overloadedSamples > rate) // plus d'une seconde
    {
        overloadedSamples = 0;
        faultFlag.store (SlotFault::cpuOverload);
    }
}
} // namespace c1202
