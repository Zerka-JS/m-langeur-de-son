// Lecture d'un AudioData à une position fractionnaire, donc à n'importe quelle vitesse : sinus
// cardinal fenêtré sur 16 points. Une position entière rend l'échantillon d'origine, intact.
#pragma once

#include "core/media/AudioData.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace c1202::dsp
{
class SincReader
{
public:
    // La table est calculée au premier appel : à faire hors du thread audio.
    static const SincReader& shared()
    {
        static const SincReader reader;
        return reader;
    }

    void read (const AudioData& audio, double position, float& left, float& right) const noexcept
    {
        const double whole = std::floor (position);
        const auto index   = (std::int64_t) whole;
        const auto length  = audio.length();
        // En double : arrondie en float, une fraction tout près de 1 vaudrait 1 et sortirait de la table.
        const double fraction = position - whole;
        const float* l = audio.side (0);
        const float* r = audio.side (1);
        if (fraction == 0.0)
        {
            const bool inside = index >= 0 && index < length;
            left  = inside ? l[index] : 0.0f;
            right = inside ? r[index] : 0.0f;
            return;
        }

        const double phase = fraction * kPhases;
        const auto row     = (std::size_t) phase;
        const auto blend   = (float) (phase - (double) row);
        const auto& a = table[row];
        const auto& b = table[row + 1];
        const auto first = index - kTaps / 2 + 1;
        const int from = (int) std::max<std::int64_t> (0, -first), to = (int) std::min<std::int64_t> (kTaps, length - first);
        float sumL = 0.0f, sumR = 0.0f;
        for (int i = from; i < to; ++i)
        {
            const auto k = (std::size_t) i;
            const float weight = a[k] + (b[k] - a[k]) * blend;
            sumL += l[first + i] * weight;
            sumR += r[first + i] * weight;
        }
        left  = sumL;
        right = sumR;
    }

private:
    static constexpr int kTaps = 16, kPhases = 256;

    SincReader()
    {
        constexpr double pi = 3.14159265358979323846, cutoff = 0.96, beta = 7.0;
        const auto bessel = [] (double x) // I0, pour la fenêtre de Kaiser
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 25; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        };
        for (std::size_t p = 0; p < table.size(); ++p)
        {
            double sum = 0.0;
            std::array<double, kTaps> weights {};
            for (int i = 0; i < kTaps; ++i)
            {
                const double x = (double) (i - kTaps / 2 + 1) - (double) p / kPhases;
                const double w = x / (kTaps / 2);
                const double window = std::abs (w) >= 1.0 ? 0.0 : bessel (beta * std::sqrt (1.0 - w * w)) / bessel (beta);
                const double sinc = std::abs (x) < 1e-9 ? cutoff : std::sin (pi * x * cutoff) / (pi * x);
                sum += weights[(std::size_t) i] = sinc * window;
            }
            for (std::size_t i = 0; i < kTaps; ++i) // gain unité exact en continu
                table[p][i] = (float) (weights[i] / sum);
        }
    }

    std::array<std::array<float, kTaps>, kPhases + 1> table {};
};
} // namespace c1202::dsp
