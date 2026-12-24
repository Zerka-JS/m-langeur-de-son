// Matrice 8 strips × 8 bus, équivalent logiciel du mixeur de Voicemeeter Potato.
// Utilisée par les moteurs dont nous possédons le graphe (PipeWire, JACK, simulation).
#pragma once

#include "core/dsp/DspPrimitives.h"
#include "core/util/RealtimeSwap.h"
#include "routing/IRouterAudioProcessor.h"

#include <atomic>
#include <mutex>
#include <vector>

namespace c1202
{
class RouterMixEngine
{
public:
    static constexpr int kNumInputs  = kNumStrips * 2; // strip 1 G, strip 1 D, strip 2 G...
    static constexpr int kNumOutputs = kNumBuses * 2;  // A1 G, A1 D, A2 G...

    RouterMixEngine();

    // --- Hors temps réel ---
    void setProcessor (IRouterAudioProcessor* p) noexcept { processor.store (p); }
    void setParams (const RouterParams&);
    RouterParams params() const;
    template <typename Edit> void edit (Edit&& change)
    {
        const std::scoped_lock lock (mutex);
        change (current);
        shared.write (current);
    }
    RouterLevels readLevels() noexcept;
    double sampleRate() const noexcept { return rate.load (std::memory_order_relaxed); }
    int blockSize() const noexcept { return lastBlock.load (std::memory_order_relaxed); }
    std::uint64_t processedBlocks() const noexcept { return blocks.load (std::memory_order_relaxed); }

    // --- Temps réel ---
    // Un pointeur nul désigne un port non connecté.
    void process (const float* const* inputs, float* const* outputs, int numSamples, double sampleRate) noexcept;

private:
    static constexpr int kChunk = 1024;
    void processChunk (const float* const* inputs, float* const* outputs, int offset, int n) noexcept;

    mutable std::mutex mutex; // sérialise les écrivains, jamais pris par le thread audio
    RouterParams current;
    TripleBuffer<RouterParams> shared;
    std::atomic<IRouterAudioProcessor*> processor { nullptr };

    std::array<dsp::Smoothed, kNumStrips> stripGain;
    std::array<std::array<dsp::Smoothed, kNumBuses>, kNumStrips> routeGain;
    std::array<dsp::Smoothed, kNumBuses> busGain;
    std::array<std::array<std::array<float, kChunk>, 2>, kNumStrips> strips {};
    std::array<std::array<std::array<float, kChunk>, 2>, kNumBuses> buses {};
    std::array<std::array<dsp::PeakMeter, 2>, kNumStrips> stripMeters;
    std::array<std::array<dsp::PeakMeter, 2>, kNumBuses> busMeters;

    std::atomic<double> rate { 0.0 };
    std::atomic<int> lastBlock { 0 };
    std::atomic<std::uint64_t> blocks { 0 };
};
} // namespace c1202
