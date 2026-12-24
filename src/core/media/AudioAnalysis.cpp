#include "AudioAnalysis.h"

#include "core/util/Decibels.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace c1202
{
namespace
{
constexpr double kTwoPi = 6.283185307179586;

// Filtre à un pôle : bien assez sélectif pour colorer une forme d'onde et suivre des attaques.
struct OnePole
{
    OnePole (double hz, double rate) : k ((float) (1.0 - std::exp (-kTwoPi * hz / rate))) {}
    float process (float x) noexcept { return state += (x - state) * k; }
    float k, state = 0.0f;
};

// Énergie de chaque bande, puis attaques : hausse du niveau en dB d'une trame à l'autre.
struct Onsets
{
    std::vector<float> all, bass; // bass sert à poser les temps sur la grosse caisse
    double frameRate = 0.0;
};

std::vector<float> rises (const std::vector<float>& energy)
{
    constexpr float kIgnored = 0.1f; // 1 dB : ondulation d'un son tenu, pas une attaque
    std::vector<float> out (energy.size(), 0.0f);
    const auto top = energy.empty() ? 0.0f : *std::max_element (energy.begin(), energy.end());
    if (top <= 0.0f)
        return out;
    const auto level = [&] (std::size_t i) { return std::log10 (energy[i] / top + 1.0e-4f); };
    for (std::size_t i = 2; i < energy.size(); ++i)
        out[i] = std::max (0.0f, level (i) - std::min (level (i - 1), level (i - 2)) - kIgnored);
    return out;
}

// Retire la moyenne locale : seules restent les attaques qui dépassent leur voisinage.
void sharpen (std::vector<float>& v, int radius)
{
    std::vector<double> sum (v.size() + 1, 0.0);
    for (std::size_t i = 0; i < v.size(); ++i)
        sum[i + 1] = sum[i] + v[i];
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        const auto a = i > (std::size_t) radius ? i - (std::size_t) radius : 0, b = std::min (v.size(), i + (std::size_t) radius + 1);
        v[i] = std::max (0.0f, v[i] - (float) ((sum[b] - sum[a]) / (double) (b - a)));
    }
}

// Force de la pulsation de période `period` (en trames), et sa phase, sur les `length` premières trames.
std::complex<double> pulse (const std::vector<float>& v, double period, std::size_t start, std::size_t length)
{
    const auto step = std::polar (1.0, -kTwoPi / period), windowStep = std::polar (1.0, kTwoPi / (double) length);
    std::complex<double> sum = 0.0, turn = std::polar (1.0, -kTwoPi * std::fmod ((double) start / period, 1.0)), window = 1.0;
    for (std::size_t i = start; i < start + length; ++i)
    {
        sum += (double) v[i] * (1.0 - window.real()) * turn; // fenêtre de Hann : les bords ne faussent pas la mesure
        turn *= step;
        window *= windowStep;
    }
    return sum;
}

void findTempo (const Onsets& onsets, AudioAnalysis& result)
{
    const auto& v = onsets.all;
    const double fps = onsets.frameRate;
    if ((double) v.size() < 6.0 * fps) // trop court pour une pulsation fiable
        return;

    // 1. Période approchée, par autocorrélation : un bon tempo se retrouve aussi à 2 et 4 temps.
    const auto correlation = [&v] (std::size_t lag)
    {
        double sum = 0.0;
        for (std::size_t i = lag; i < v.size(); ++i)
            sum += (double) v[i] * v[i - lag];
        return sum / (double) (v.size() - lag);
    };
    const auto shortest = (std::size_t) std::floor (fps * 60.0 / kMaxBpm), longest = (std::size_t) std::ceil (fps * 60.0 / kMinBpm);
    std::vector<double> table (std::min (v.size() / 2, 4 * longest + 4));
    for (std::size_t lag = 0; lag < table.size(); ++lag)
        table[lag] = correlation (lag);
    const auto at = [&table] (double lag)
    {
        double best = 0.0; // tolère une trame d'écart
        for (int d = -1; d <= 1; ++d)
            if (const auto i = (std::ptrdiff_t) std::lround (lag) + d; i > 0 && i < (std::ptrdiff_t) table.size())
                best = std::max (best, table[(std::size_t) i]);
        return best;
    };
    double bestScore = 0.0, period = 0.0;
    for (double lag = (double) shortest; lag <= (double) longest; lag += 0.25)
    {
        const double octaves = std::log2 (fps * 60.0 / lag / 122.0);
        const double here    = at (lag); // en facteur : écarte les périodes qui ne valent qu'une fois doublées
        const double score   = here * (here + 0.7 * at (2.0 * lag) + 0.5 * at (4.0 * lag)) * std::exp (-0.5 * octaves * octaves / 0.36);
        if (score > bestScore)
        {
            bestScore = score;
            period    = lag;
        }
    }
    if (period <= 0.0 || table[0] <= 0.0 || at (period) < 0.06 * table[0])
        return;

    // 2. Période exacte : on affine en doublant la durée observée, pour que la grille tombe encore
    //    juste au bout de dix minutes.
    auto length = std::min (v.size(), (std::size_t) (10.0 * fps));
    const auto middle = v.size() / 2;
    const auto windowStart = [&] { return middle > length / 2 ? std::min (middle - length / 2, v.size() - length) : 0; };
    double range = 0.03 * period;
    while (true)
    {
        double best = -1.0, chosen = period;
        const double step = 0.1 * period * period / (double) length; // une fraction de la largeur du pic
        // Le temps et ses divisions en deux et en quatre : plus le motif est fin, plus la mesure est précise.
        const auto force = [&] (double p)
        {
            double sum = 0.0;
            for (const double division : { 1.0, 2.0, 4.0 })
                sum += std::norm (pulse (v, p / division, windowStart(), length));
            return sum;
        };
        for (double p = period - range; p <= period + range; p += step)
            if (const double f = force (p); f > best)
            {
                best   = f;
                chosen = p;
            }
        // Sommet de la parabole passant par trois points : bien plus fin que le pas.
        const double before = force (chosen - step), after = force (chosen + step), curve = before - 2.0 * best + after;
        period = curve < 0.0 ? chosen + std::clamp (0.5 * (before - after) / curve, -1.0, 1.0) * step : chosen;
        if (length == v.size())
            break;
        range  = 0.6 * period * period / (double) length;
        length = std::min (v.size(), 2 * length);
    }
    double bpm = fps * 60.0 / period;
    if (std::abs (bpm - std::round (bpm)) < 0.04) // la plupart des productions ont un tempo entier
        bpm = std::round (bpm);
    while (bpm < kMinBpm) bpm *= 2.0;
    while (bpm > kMaxBpm) bpm *= 0.5;
    period = fps * 60.0 / bpm;

    // 3. Position des temps : morceau replié sur une période, la grosse caisse pesant le plus.
    constexpr int kSlots = 96;
    std::array<double, kSlots> folded {};
    for (std::size_t i = 0; i < v.size(); ++i)
        folded[(std::size_t) (std::fmod ((double) i / period, 1.0) * kSlots) % kSlots] += 0.35 * v[i] + onsets.bass[i];
    double best = -1.0;
    int slot = 0;
    for (int s = 0; s < kSlots; ++s)
    {
        double sum = 0.0;
        for (int d = -2; d <= 2; ++d)
            sum += folded[(std::size_t) ((s + d + kSlots) % kSlots)] * (3.0 - std::abs (d));
        if (sum > best)
        {
            best = sum;
            slot = s;
        }
    }
    double centre = 0.0, weight = 0.0;
    for (int d = -2; d <= 2; ++d)
    {
        const double w = folded[(std::size_t) ((slot + d + kSlots) % kSlots)];
        centre += w * (slot + d + 0.5);
        weight += w;
    }
    // Une attaque est repérée une demi-trame après son début.
    const double phase = weight > 0.0 ? centre / weight / kSlots - 0.4 / period : 0.0;
    result.bpm       = bpm;
    result.firstBeat = std::fmod (phase + 1.0, 1.0) * 60.0 / bpm;
}
} // namespace

AudioAnalysis analyseAudio (const AudioData& audio, const std::atomic<bool>* cancelled)
{
    AudioAnalysis result;
    const auto length = (std::size_t) audio.length();
    if (length == 0)
        return result;
    const double rate = audio.sampleRate;
    const float* left = audio.side (0);
    const float* right = audio.side (1);

    constexpr std::size_t kBin = AudioAnalysis::kBinSize;
    result.bins.resize ((length + kBin - 1) / kBin);
    std::vector<std::array<float, 3>> bands (result.bins.size()); // crêtes par bande
    OnePole bassFilter (180.0, rate), bassFilter2 (180.0, rate), trebleFilter (3000.0, rate);

    // Trames d'environ 5 ms pour les attaques.
    const auto hop = (std::size_t) std::max (1.0, std::round (rate / 200.0));
    std::vector<float> bassEnergy (length / hop + 1), highEnergy (length / hop + 1), fullEnergy (length / hop + 1);

    const auto block = (std::size_t) (0.4 * rate);
    std::vector<float> loudness;
    double blockSum = 0.0;

    for (std::size_t i = 0; i < length; ++i)
    {
        if (cancelled != nullptr && i % 65536 == 0 && cancelled->load (std::memory_order_relaxed))
            return {};
        const float x = 0.5f * (left[i] + right[i]);
        const float bass = bassFilter2.process (bassFilter.process (x)), treble = x - trebleFilter.process (x), medium = x - bass - treble;

        auto& bin = result.bins[i / kBin];
        const auto scaled = (std::int8_t) std::lround (std::clamp (x, -1.0f, 1.0f) * 127.0f);
        bin.low  = i % kBin == 0 ? scaled : std::min (bin.low, scaled);
        bin.high = i % kBin == 0 ? scaled : std::max (bin.high, scaled);
        auto& b = bands[i / kBin];
        b[0] = std::max (b[0], std::abs (bass));
        b[1] = std::max (b[1], std::abs (medium));
        b[2] = std::max (b[2], std::abs (treble));

        bassEnergy[i / hop] += bass * bass;
        highEnergy[i / hop] += treble * treble;
        fullEnergy[i / hop] += x * x;

        result.peak = std::max ({ result.peak, std::abs (left[i]), std::abs (right[i]) });
        blockSum += 0.5 * ((double) left[i] * left[i] + (double) right[i] * right[i]);
        if ((i + 1) % block == 0 || i + 1 == length)
        {
            const auto count = (i + 1) % block == 0 ? block : (i + 1) % block;
            if (count * 2 >= block || loudness.empty())
                loudness.push_back ((float) (blockSum / (double) count));
            blockSum = 0.0;
        }
    }

    for (std::size_t i = 0; i < bands.size(); ++i)
    {
        const auto scale = [] (float v, float gain) { return (std::uint8_t) std::lround (std::min (1.0f, v * gain) * 255.0f); };
        result.bins[i].bass   = scale (bands[i][0], 1.3f);
        result.bins[i].medium = scale (bands[i][1], 1.3f);
        result.bins[i].treble = scale (bands[i][2], 2.0f);
    }

    std::sort (loudness.begin(), loudness.end());
    const auto from = loudness.size() * 7 / 10; // les 30 % les plus forts : ni intro, ni break
    double mean = 0.0;
    for (auto i = from; i < loudness.size(); ++i)
        mean += loudness[i];
    result.loudnessDb = gainToDb ((float) std::sqrt (mean / (double) std::max<std::size_t> (1, loudness.size() - from)));

    // Une trame est plus courte qu'une période de basse : on garde la crête des quatre dernières.
    for (std::size_t i = bassEnergy.size(); i-- > 0;)
        for (std::size_t back = 1; back <= std::min<std::size_t> (i, 3); ++back)
            bassEnergy[i] = std::max (bassEnergy[i], bassEnergy[i - back]);

    Onsets onsets;
    onsets.frameRate = rate / (double) hop;
    onsets.bass = rises (bassEnergy);
    const auto high = rises (highEnergy), full = rises (fullEnergy);
    const int radius = (int) (0.12 * onsets.frameRate);
    onsets.all.resize (full.size());
    for (std::size_t i = 0; i < full.size(); ++i)
        onsets.all[i] = onsets.bass[i] + 0.5f * high[i] + 0.5f * full[i];
    sharpen (onsets.bass, radius);
    sharpen (onsets.all, radius);
    findTempo (onsets, result);
    return result;
}
} // namespace c1202
