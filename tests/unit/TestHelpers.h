#pragma once

#include "core/dsp/ConsoleEngine.h"
#include "core/rack/IRackEffect.h"

#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

namespace c1202::test
{
constexpr double kRate = 48000.0;

inline bool waitUntil (const std::function<bool()>& condition, std::chrono::milliseconds timeout = std::chrono::seconds (5))
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (! condition())
    {
        if (std::chrono::steady_clock::now() > end)
            return false;
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
    return true;
}

// Effet de test : gain, latence déclarée ET réelle, sortie invalide à la demande.
struct FakeEffect final : IRackEffect
{
    explicit FakeEffect (float g = 1.0f, int l = 0) : gain (g), latency (l) {}

    std::string name() const override { return "Fake"; }
    void prepare (double, int) override
    {
        for (auto& d : delay)
            d.prepare (4096);
        ++prepared;
    }
    void process (float* const* stereo, int n) noexcept override
    {
        ++calls;
        for (int ch = 0; ch < 2; ++ch)
        {
            for (int i = 0; i < n; ++i)
            {
                peakSeen = std::max (peakSeen, std::abs (stereo[ch][i]));
                stereo[ch][i] *= gain;
            }
            delay[ch].process (stereo[ch], n, latency);
        }
        if (produceNaN)
            stereo[0][0] = std::numeric_limits<float>::quiet_NaN();
        if (burnSeconds > 0.0)
            for (const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double> (burnSeconds); std::chrono::steady_clock::now() < end;) {}
    }
    int latencySamples() const noexcept override { return latency; }
    std::string saveState() override { return "state-of-fake"; }

    float gain;
    std::atomic<int> latency;
    std::atomic<bool> produceNaN { false };
    double burnSeconds = 0.0;
    float peakSeen = 0.0f;
    int calls = 0, prepared = 0;
    dsp::DelayLine delay[2];
};

inline Rack::Entry entry (std::shared_ptr<IRackEffect> e, bool parallel = false)
{
    return { std::make_shared<RackSlot> (std::move (e)), parallel };
}

// Fait tourner un ConsoleEngine comme le ferait un moteur de routage idéal : routes, fader et mute
// appliqués entre les deux points d'insertion.
struct EngineHarness
{
    static constexpr int kBlock = 256;

    ConsoleEngine engine;
    RouterLayout layout; // les strips et bus absents arrivent sans canaux, comme sous Banana
    std::array<StripParams, kNumStrips> strips;
    std::array<std::array<std::vector<float>, 2>, kNumStrips> in;
    std::array<std::array<std::vector<float>, 2>, kNumBuses> out;

    EngineHarness()
    {
        for (auto& s : strips)
            s.routes[A1] = true;
        clearInputs();
        runBlock(); // demande la préparation
        engine.service();
    }

    void clearInputs()
    {
        for (auto& s : in)
            for (auto& ch : s)
                ch.assign (kBlock, 0.0f);
        for (auto& b : out)
            for (auto& ch : b)
                ch.assign (kBlock, 0.0f);
    }

    void setInput (int strip, float left, float right)
    {
        std::fill (in[(size_t) strip][0].begin(), in[(size_t) strip][0].end(), left);
        std::fill (in[(size_t) strip][1].begin(), in[(size_t) strip][1].end(), right);
    }

    void runBlock()
    {
        auto work = in;
        StripBlock sb;
        sb.numSamples = kBlock;
        sb.sampleRate = kRate;
        sb.audible = audibleStrips (strips);
        for (size_t s = 0; s < work.size(); ++s)
        {
            if (layout.strips[s])
                sb.channels[s] = { work[s][0].data(), work[s][1].data() };
            sb.faderGain[s] = faderGain (strips[s].gainDb);
        }
        engine.processStrips (sb);

        BusBlock bb;
        bb.numSamples = kBlock;
        bb.sampleRate = kRate;
        for (size_t b = 0; b < out.size(); ++b)
        {
            for (size_t side = 0; side < 2; ++side)
            {
                std::fill (out[b][side].begin(), out[b][side].end(), 0.0f);
                for (size_t s = 0; s < work.size(); ++s)
                    if (strips[s].routes[b] && sb.audible[s] && layout.strips[s])
                        for (int i = 0; i < kBlock; ++i)
                            out[b][side][(size_t) i] += work[s][side][(size_t) i] * sb.faderGain[s];
            }
            if (layout.buses[b])
                bb.channels[b] = { out[b][0].data(), out[b][1].data() };
        }
        engine.processBuses (bb);
    }

    void settle (int blocks = 60) { for (int i = 0; i < blocks; ++i) runBlock(); }
    float last (int bus, int side = 0) const { return out[(size_t) bus][(size_t) side].back(); }

    // Injecte une impulsion sur les strips donnés et renvoie la sortie du bus sur plusieurs blocs.
    std::vector<float> impulse (std::initializer_list<int> targets, int bus, int blocks = 12)
    {
        clearInputs();
        for (const int s : targets)
            in[(size_t) s][0][0] = in[(size_t) s][1][0] = 1.0f;
        std::vector<float> result;
        for (int b = 0; b < blocks; ++b)
        {
            runBlock();
            result.insert (result.end(), out[(size_t) bus][0].begin(), out[(size_t) bus][0].end());
            clearInputs();
        }
        return result;
    }
};

inline std::vector<size_t> nonZeroPositions (const std::vector<float>& v, float threshold = 1e-4f)
{
    std::vector<size_t> p;
    for (size_t i = 0; i < v.size(); ++i)
        if (std::abs (v[i]) > threshold)
            p.push_back (i);
    return p;
}
} // namespace c1202::test
