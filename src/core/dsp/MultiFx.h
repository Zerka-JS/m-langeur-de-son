// Effet interne à 16 programmes, dans l'esprit du processeur FX de la console : un sélecteur et un
// seul réglage (PARAMETER). Les algorithmes sont originaux, ils ne cherchent pas à imiter le DSP
// d'origine. La sortie est 100 % « wet ».
#pragma once

#include "DspPrimitives.h"
#include "core/model/ConsoleSpec.h"
#include "core/rack/IRackEffect.h"

#include <array>
#include <atomic>
#include <vector>

namespace c1202
{
class MultiFx final : public IRackEffect
{
public:
    // Tout thread.
    void setProgram (int program) noexcept;
    void setParameter (float normalised) noexcept;

    std::string name() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (float* const* stereo, int numSamples) noexcept override;
    int latencySamples() const noexcept override { return 0; }

private:
    // Réseau de Schroeder/Moorer : 8 peignes amortis en parallèle puis 4 passe-tout.
    class Tank
    {
    public:
        void prepare (double sampleRate);
        void reset() noexcept;
        void configure (float decaySeconds, float damping, float size) noexcept;
        void process (float& left, float& right) noexcept;

    private:
        struct Comb { std::vector<float> buffer; size_t length = 1, pos = 0; float feedback = 0, store = 0; };
        struct AllPass { std::vector<float> buffer; size_t pos = 0; };
        std::array<std::array<Comb, 8>, 2> combs;
        std::array<std::array<AllPass, 4>, 2> allPasses;
        double rate = 48000.0;
        float damp = 0.3f, level = 1.0f;
    };

    // Ligne à retard à lecture fractionnaire, pour les échos et les modulations.
    class Line
    {
    public:
        void prepare (int maxSamples) { buffer.assign ((size_t) maxSamples + 4, 0.0f); pos = 0; }
        void reset() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); }
        void write (float x) noexcept { buffer[pos] = x; pos = (pos + 1) % buffer.size(); }
        float read (float delaySamples) const noexcept;

    private:
        std::vector<float> buffer;
        size_t pos = 0;
    };

    void applyProgram() noexcept;
    void processSample (float& left, float& right) noexcept;

    std::atomic<int> requestedProgram { 0 };
    std::atomic<float> requestedParameter { 0.5f };

    double rate = 48000.0;
    int program = 0;
    float appliedParameter = -1.0f;
    dsp::Smoothed fade, delayTime;
    Tank tank;
    std::array<Line, 2> lines;
    std::array<std::array<float, 6>, 2> phaserState {};
    std::array<float, 2> phaserFeedback {}, toneState {};
    float lfoPhase = 0, lfoIncrement = 0, depth = 0, feedback = 0, gateEnvelope = 0, gateRelease = 0;
};
} // namespace c1202
