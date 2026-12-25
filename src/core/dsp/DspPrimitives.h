// Briques DSP élémentaires : lissage, biquad, ligne à retard, crête-mètre.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <vector>

namespace c1202::dsp
{
inline constexpr float kPi = 3.14159265358979323846f;

// Rampe linéaire de durée fixe : évite les « zips » lors des mouvements de commandes.
class Smoothed
{
public:
    void prepare (double sampleRate, double seconds = 0.01) noexcept
    {
        rampLength = std::max (1, static_cast<int> (sampleRate * seconds));
        snap (target);
    }

    void snap (float value) noexcept { current = target = value; remaining = 0; }

    void setTarget (float value) noexcept
    {
        if (value == target)
            return;
        target    = value;
        remaining = rampLength;
        step      = (target - current) / static_cast<float> (rampLength);
    }

    float next() noexcept
    {
        if (remaining > 0)
        {
            current = (--remaining == 0) ? target : current + step;
        }
        return current;
    }

    bool isSmoothing() const noexcept { return remaining > 0; }
    float value() const noexcept { return current; }

private:
    float current = 0.0f, target = 0.0f, step = 0.0f;
    int remaining = 0, rampLength = 480;
};

// Biquad en forme directe II transposée, coefficients « RBJ cookbook ». En double pour les filtres étroits
// et graves, où la simple précision ajoute du souffle.
template <typename T>
class BasicBiquad
{
public:
    static constexpr T kButterworth = static_cast<T> (0.7071);

    void reset() noexcept { z1 = z2 = 0; }

    void setLowShelf (double sr, T hz, T gainDb, T q = kButterworth) noexcept
    {
        const auto s = design (sr, hz, q);
        const T a = std::pow (T (10), gainDb / 40), r = 2 * std::sqrt (a) * s.alpha;
        set (a * ((a + 1) - (a - 1) * s.cos + r), 2 * a * ((a - 1) - (a + 1) * s.cos),
             a * ((a + 1) - (a - 1) * s.cos - r), (a + 1) + (a - 1) * s.cos + r,
             -2 * ((a - 1) + (a + 1) * s.cos), (a + 1) + (a - 1) * s.cos - r);
    }

    void setHighShelf (double sr, T hz, T gainDb, T q = kButterworth) noexcept
    {
        const auto s = design (sr, hz, q);
        const T a = std::pow (T (10), gainDb / 40), r = 2 * std::sqrt (a) * s.alpha;
        set (a * ((a + 1) + (a - 1) * s.cos + r), -2 * a * ((a - 1) + (a + 1) * s.cos),
             a * ((a + 1) + (a - 1) * s.cos - r), (a + 1) - (a - 1) * s.cos + r,
             2 * ((a - 1) - (a + 1) * s.cos), (a + 1) - (a - 1) * s.cos - r);
    }

    void setPeak (double sr, T hz, T gainDb, T q) noexcept
    {
        const auto s = design (sr, hz, q);
        const T a = std::pow (T (10), gainDb / 40);
        set (1 + s.alpha * a, -2 * s.cos, 1 - s.alpha * a, 1 + s.alpha / a, -2 * s.cos, 1 - s.alpha / a);
    }

    void setHighPass (double sr, T hz, T q = kButterworth) noexcept
    {
        const auto s = design (sr, hz, q);
        set ((1 + s.cos) / 2, -(1 + s.cos), (1 + s.cos) / 2, 1 + s.alpha, -2 * s.cos, 1 - s.alpha);
    }

    void setLowPass (double sr, T hz, T q = kButterworth) noexcept
    {
        const auto s = design (sr, hz, q);
        set ((1 - s.cos) / 2, 1 - s.cos, (1 - s.cos) / 2, 1 + s.alpha, -2 * s.cos, 1 - s.alpha);
    }

    void setNotch (double sr, T hz, T q) noexcept
    {
        const auto s = design (sr, hz, q);
        set (1, -2 * s.cos, 1, 1 + s.alpha, -2 * s.cos, 1 - s.alpha);
    }

    void setAllPass (double sr, T hz) noexcept
    {
        const auto s = design (sr, hz, kButterworth);
        set (1 - s.alpha, -2 * s.cos, 1 + s.alpha, 1 + s.alpha, -2 * s.cos, 1 - s.alpha);
    }

    T process (T x) noexcept
    {
        const T y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    // Gain du filtre à cette fréquence, pour tracer sa courbe.
    double magnitude (double sr, double hz) const noexcept
    {
        const auto z   = std::polar (1.0, -2.0 * kPiExact * hz / sr);
        const auto top = (double) b0 + z * ((double) b1 + z * (double) b2), bottom = 1.0 + z * ((double) a1 + z * (double) a2);
        return std::abs (top) / std::abs (bottom);
    }

private:
    static constexpr double kPiExact = 3.14159265358979323846;
    struct Design { T cos, alpha; };

    static Design design (double sr, T hz, T q) noexcept
    {
        const T f = std::min (hz, static_cast<T> (sr * 0.49));
        const T w = 2 * static_cast<T> (kPiExact) * f / static_cast<T> (sr);
        return { std::cos (w), std::sin (w) / (2 * q) };
    }

    void set (T nb0, T nb1, T nb2, T na0, T na1, T na2) noexcept
    {
        const T inv = 1 / na0;
        b0 = nb0 * inv; b1 = nb1 * inv; b2 = nb2 * inv;
        a1 = na1 * inv; a2 = na2 * inv;
    }

    T b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
};
using Biquad = BasicBiquad<float>;

// Isolateur 3 bandes des tables de DJ : chaque bande peut être coupée net. Coupures Linkwitz-Riley
// 24 dB/octave ; tous les gains à 1, la somme est plate.
class Isolator
{
public:
    static constexpr float kLowHz = 250.0f, kHighHz = 2500.0f;

    void prepare (double sr) noexcept
    {
        for (auto& f : bassPass) f.setLowPass (sr, kLowHz);
        for (auto& f : bassCut) f.setHighPass (sr, kLowHz);
        for (auto& f : treblePass) f.setHighPass (sr, kHighHz);
        for (auto& f : trebleCut) f.setLowPass (sr, kHighHz);
        align.setAllPass (sr, kHighHz);
        reset();
    }
    void reset() noexcept
    {
        for (auto* pair : { &bassPass, &bassCut, &treblePass, &trebleCut })
            for (auto& f : *pair)
                f.reset();
        align.reset();
    }
    float process (float x, float lowGain, float midGain, float highGain) noexcept
    {
        const float bass = align.process (bassPass[1].process (bassPass[0].process (x)));
        const float rest = bassCut[1].process (bassCut[0].process (x));
        return bass * lowGain + trebleCut[1].process (trebleCut[0].process (rest)) * midGain + treblePass[1].process (treblePass[0].process (rest)) * highGain;
    }

private:
    std::array<Biquad, 2> bassPass, bassCut, treblePass, trebleCut;
    Biquad align;
};

// Filtre à variable d'état (forme TPT) : sa fréquence peut bouger à chaque échantillon sans claquer.
class SweepFilter
{
public:
    void reset() noexcept { s1 = s2 = 0.0f; }
    static float coefficient (double sr, float hz) noexcept { return std::tan (kPi * std::min (hz, (float) sr * 0.45f) / (float) sr); }

    float process (float x, float g, bool highPass) noexcept
    {
        constexpr float k = 1.1f; // légère résonance, pour que le balayage s'entende
        const float a = 1.0f / (1.0f + g * (g + k));
        const float band = a * (s1 + g * (x - s2)), low = s2 + g * band;
        s1 = 2.0f * band - s1;
        s2 = 2.0f * low - s2;
        return highPass ? x - k * band - low : low;
    }

private:
    float s1 = 0.0f, s2 = 0.0f;
};

// Retard entier, taille fixée dans prepare(). Sert à la compensation de latence (PDC).
class DelayLine
{
public:
    void prepare (int maxDelaySamples)
    {
        std::size_t size = 1;
        while (size < static_cast<std::size_t> (maxDelaySamples) + 1)
            size <<= 1;
        buffer.assign (size, 0.0f);
        mask = size - 1;
        writePos = 0;
    }

    void reset() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); }
    int maxDelay() const noexcept { return static_cast<int> (mask); }

    void process (float* data, int numSamples, int delay) noexcept
    {
        if (buffer.empty())
            return;
        const auto d = static_cast<std::size_t> (std::clamp (delay, 0, maxDelay()));
        for (int i = 0; i < numSamples; ++i)
        {
            buffer[writePos & mask] = data[i];
            data[i] = buffer[(writePos - d) & mask];
            ++writePos;
        }
    }

private:
    std::vector<float> buffer;
    std::size_t mask = 0, writePos = 0;
};

// Crête maximale depuis la dernière lecture par l'UI.
class PeakMeter
{
public:
    void push (const float* data, int numSamples) noexcept
    {
        float peak = 0.0f;
        for (int i = 0; i < numSamples; ++i)
            peak = std::max (peak, std::abs (data[i]));
        push (peak);
    }

    void push (float peak) noexcept
    {
        auto previous = value.load (std::memory_order_relaxed);
        while (peak > previous && ! value.compare_exchange_weak (previous, peak, std::memory_order_relaxed)) {}
    }

    float read() noexcept { return value.exchange (0.0f, std::memory_order_relaxed); }

private:
    std::atomic<float> value { 0.0f };
};
} // namespace c1202::dsp
