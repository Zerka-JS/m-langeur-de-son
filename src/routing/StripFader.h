// Fader, mute et matrice de sorties d'une voie, sans clic. Sert partout où c'est nous, et non le moteur
// de routage, qui mélangeons : graphe PipeWire ou JACK, voies absentes de Voicemeeter Banana.
#pragma once

#include "core/dsp/DspPrimitives.h"
#include "routing/IRouterAudioProcessor.h"

namespace c1202
{
class StripFader
{
public:
    // --- Temps réel ---
    void prepare (double sampleRate) noexcept
    {
        gain.prepare (sampleRate);
        for (auto& r : route)
            r.prepare (sampleRate);
    }

    // Applique le gain à la voie, puis l'ajoute aux bus demandés. Un bus nul est ignoré.
    void mix (const std::array<float*, 2>& strip, float targetGain, const RouteMask& routes, const BusBlock& buses) noexcept
    {
        const int n = buses.numSamples;
        gain.setTarget (targetGain);
        for (int i = 0; i < n; ++i)
        {
            const float g = gain.next();
            strip[0][i] *= g;
            strip[1][i] *= g;
        }
        for (size_t side = 0; side < 2; ++side)
            meter[side].push (strip[side], n);

        for (size_t b = 0; b < route.size(); ++b)
        {
            auto& r = route[b];
            r.setTarget (routes[b] ? 1.0f : 0.0f);
            const auto& bus = buses.channels[b];
            if (bus[0] == nullptr || (! r.isSmoothing() && r.value() == 0.0f))
                continue;
            for (int i = 0; i < n; ++i)
            {
                const float g = r.next();
                bus[0][i] += strip[0][i] * g;
                bus[1][i] += strip[1][i] * g;
            }
        }
    }

    // --- Hors temps réel ---
    StereoLevel readLevel() noexcept { return { meter[0].read(), meter[1].read() }; }

private:
    dsp::Smoothed gain;
    std::array<dsp::Smoothed, kNumBuses> route;
    std::array<dsp::PeakMeter, 2> meter;
};
} // namespace c1202
