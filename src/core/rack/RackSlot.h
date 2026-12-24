// Un emplacement du rack : l'effet, son bypass, son dry/wet compensé en latence et la mesure CPU.
#pragma once

#include "IRackEffect.h"
#include "core/dsp/DspPrimitives.h"

#include <atomic>
#include <memory>
#include <vector>

namespace c1202
{
// Au-delà, la latence n'est plus compensée (0,34 s à 48 kHz).
inline constexpr int kMaxCompensatedLatency = 16384;

enum class SlotFault
{
    none,
    invalidOutput, // le plugin a produit des NaN ou des infinis : sortie coupée
    cpuOverload    // charge durablement au-dessus de la limite : slot mis en bypass
};

class RackSlot
{
public:
    explicit RackSlot (std::shared_ptr<IRackEffect> effectToHost);

    // --- Thread de messages ---
    void prepare (double sampleRate, int maxBlockSize); // traitement suspendu
    bool isPreparedFor (double sampleRate, int maxBlockSize) const noexcept { return sampleRate == rate && maxBlockSize == maxBlock; }
    void setBypass (bool) noexcept;
    void setWet (float) noexcept;
    void setCpuLimit (float fractionOfBlock) noexcept { cpuLimit.store (fractionOfBlock); } // 0 = sans limite
    void clearFault() noexcept { faultFlag.store (SlotFault::none); }

    // --- Tout thread ---
    float cpuLoad() const noexcept { return load.load (std::memory_order_relaxed); } // part de la durée du bloc
    SlotFault fault() const noexcept { return faultFlag.load(); }
    bool isBypassed() const noexcept { return bypassed.load(); }
    int latencySamples() const noexcept;
    IRackEffect& effect() noexcept { return *hosted; }

    // --- Thread audio ---
    void process (float* const* stereo, int numSamples) noexcept;

private:
    void measure (double seconds, int numSamples) noexcept;

    std::shared_ptr<IRackEffect> hosted;
    std::atomic<bool> bypassed { false };
    std::atomic<float> wetTarget { 1.0f }, cpuLimit { 0.0f }, load { 0.0f };
    std::atomic<SlotFault> faultFlag { SlotFault::none };

    double rate = 48000.0;
    int maxBlock = 0;
    int overloadedSamples = 0;
    dsp::Smoothed wet;
    dsp::DelayLine dryDelay[2];
    std::vector<float> dry[2];
};
} // namespace c1202
