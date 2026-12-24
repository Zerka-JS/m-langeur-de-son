// Briques DSP élémentaires : lissage, biquad, ligne à retard, crête-mètre.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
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

// Biquad en forme directe II transposée, coefficients « RBJ cookbook ».
class Biquad
{
public:
    void reset() noexcept { z1 = z2 = 0.0f; }

    void setLowShelf (double sr, float hz, float gainDb) noexcept
    {
        const auto s = design (sr, hz, 0.7071f);
        const float a = std::pow (10.0f, gainDb / 40.0f), r = 2.0f * std::sqrt (a) * s.alpha;
        set (a * ((a + 1) - (a - 1) * s.cos + r), 2 * a * ((a - 1) - (a + 1) * s.cos),
             a * ((a + 1) - (a - 1) * s.cos - r), (a + 1) + (a - 1) * s.cos + r,
             -2 * ((a - 1) + (a + 1) * s.cos), (a + 1) + (a - 1) * s.cos - r);
    }

    void setHighShelf (double sr, float hz, float gainDb) noexcept
    {
        const auto s = design (sr, hz, 0.7071f);
        const float a = std::pow (10.0f, gainDb / 40.0f), r = 2.0f * std::sqrt (a) * s.alpha;
        set (a * ((a + 1) + (a - 1) * s.cos + r), -2 * a * ((a - 1) + (a + 1) * s.cos),
             a * ((a + 1) + (a - 1) * s.cos - r), (a + 1) - (a - 1) * s.cos + r,
             2 * ((a - 1) - (a + 1) * s.cos), (a + 1) - (a - 1) * s.cos - r);
    }

    void setPeak (double sr, float hz, float gainDb, float q) noexcept
    {
        const auto s = design (sr, hz, q);
        const float a = std::pow (10.0f, gainDb / 40.0f);
        set (1 + s.alpha * a, -2 * s.cos, 1 - s.alpha * a, 1 + s.alpha / a, -2 * s.cos, 1 - s.alpha / a);
    }

    void setHighPass (double sr, float hz) noexcept
    {
        const auto s = design (sr, hz, 0.7071f);
        set ((1 + s.cos) / 2, -(1 + s.cos), (1 + s.cos) / 2, 1 + s.alpha, -2 * s.cos, 1 - s.alpha);
    }

    float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

private:
    struct Design { float cos, alpha; };

    static Design design (double sr, float hz, float q) noexcept
    {
        const float f = std::min (hz, static_cast<float> (sr * 0.49));
        const float w = 2.0f * kPi * f / static_cast<float> (sr);
        return { std::cos (w), std::sin (w) / (2.0f * q) };
    }

    void set (float nb0, float nb1, float nb2, float na0, float na1, float na2) noexcept
    {
        const float inv = 1.0f / na0;
        b0 = nb0 * inv; b1 = nb1 * inv; b2 = nb2 * inv;
        a1 = na1 * inv; a2 = na2 * inv;
    }

    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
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
