// Sons de synthèse et table d'accueil pour tester les platines et le studio sans console.
#pragma once

#include "TestHelpers.h"
#include "control/MediaPool.h"
#include "core/dsp/ConsoleGuest.h"
#include "core/media/AudioAnalysis.h"
#include "core/media/DiskRecorder.h"
#include "core/media/WavWriter.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>

namespace c1202::test
{
inline std::shared_ptr<AudioData> makeAudio (double seconds, const std::function<float (double)>& wave, double rate = kRate)
{
    auto a = std::make_shared<AudioData>();
    a->sampleRate = rate;
    a->channels[0].resize ((size_t) std::llround (seconds * rate));
    for (size_t i = 0; i < a->channels[0].size(); ++i)
        a->channels[0][i] = wave ((double) i / rate);
    return a;
}

// Chaque échantillon vaut son rang (à un facteur près) : une sortie dit exactement d'où elle vient.
constexpr float kRampStep = 1.0e-6f;
inline std::shared_ptr<AudioData> makeRamp (double seconds, double rate = kRate)
{
    return makeAudio (seconds, [rate] (double t) { return (float) std::llround (t * rate) * kRampStep; }, rate);
}

// Grosse caisse à chaque temps, charley entre deux, et une nappe pour brouiller les pistes.
inline std::shared_ptr<AudioData> makeBeat (double bpm, double firstBeat, double seconds, double rate = 44100.0)
{
    return makeAudio (seconds, [=] (double t)
    {
        const double beat = 60.0 / bpm, since = std::fmod (t - firstBeat + 100.0 * beat, beat), half = std::fmod (since + 0.5 * beat, beat);
        const double kick = std::exp (-since * 18.0) * std::sin (6.2831853 * (50.0 + 90.0 * std::exp (-since * 40.0)) * since);
        const double hat  = 0.25 * std::exp (-half * 90.0) * std::sin (t * 51234.567);
        const double pad  = 0.08 * (std::sin (6.2831853 * 220.0 * t) + std::sin (6.2831853 * 277.2 * t));
        return (float) (0.6 * kick + hat + pad);
    }, rate);
}

// Remplace la console : neuf destinations et le casque, en mémoire.
struct GuestHarness
{
    static constexpr int kBlock = 256;
    std::array<std::array<std::vector<float>, 2>, kNumDestinations> out;
    std::array<std::vector<float>, 2> cue;

    explicit GuestHarness (IConsoleGuest& g) : guest (g) { guest.prepare (kRate, kBlock); }

    bool run (int blocks = 1) // ajoute à la suite dans `out` et `cue`
    {
        bool usesCue = false;
        for (int b = 0; b < blocks; ++b)
        {
            GuestMix mix;
            mix.numSamples = kBlock;
            mix.sampleRate = kRate;
            const auto extend = [] (std::array<std::vector<float>, 2>& pair, std::array<float*, 2>& target)
            {
                for (size_t side = 0; side < 2; ++side)
                {
                    pair[side].resize (pair[side].size() + kBlock, 0.0f);
                    target[side] = pair[side].data() + pair[side].size() - kBlock;
                }
            };
            for (size_t d = 0; d < out.size(); ++d)
                extend (out[d], mix.targets[d].audio);
            extend (cue, mix.cue);
            guest.beginBlock (kBlock);
            usesCue = guest.render (mix) || usesCue;
        }
        return usesCue;
    }
    void clear()
    {
        for (auto& pair : out)
            for (auto& side : pair)
                side.clear();
        for (auto& side : cue)
            side.clear();
    }
    const std::vector<float>& left (int destination) const { return out[(size_t) destination][0]; }

    IConsoleGuest& guest;
};

inline float peakOf (const std::vector<float>& v, size_t from = 0)
{
    float peak = 0.0f;
    for (size_t i = from; i < v.size(); ++i)
        peak = std::max (peak, std::abs (v[i]));
    return peak;
}

// Plus grand écart entre deux échantillons voisins : un claquement s'y voit.
inline float roughness (const std::vector<float>& v)
{
    float jump = 0.0f;
    for (size_t i = 1; i < v.size(); ++i)
        jump = std::max (jump, std::abs (v[i] - v[i - 1]));
    return jump;
}

// Fichiers imaginaires, servis au MediaPool.
struct FakeFiles
{
    std::map<std::string, std::shared_ptr<const AudioData>> files;
    std::atomic<int> reads { 0 };
    AudioDecoder decoder()
    {
        return [this] (const std::string& path, std::string& error, std::atomic<float>&, const std::atomic<bool>&) -> std::shared_ptr<const AudioData>
        {
            ++reads;
            if (const auto it = files.find (path); it != files.end())
                return it->second;
            error = "Fichier introuvable.";
            return nullptr;
        };
    }
};

struct TemporaryFolder
{
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("console1202-" + std::to_string (std::chrono::steady_clock::now().time_since_epoch().count()));
    // Où aucun système ne laisse écrire : un dossier à l'intérieur d'un fichier.
    std::string impossible() const
    {
        std::filesystem::create_directories (path);
        std::ofstream (path / "fichier") << "x";
        return fromPath (path / "fichier" / "x.wav");
    }
    ~TemporaryFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all (path, ignored);
    }
};

// Lit un WAV 24 bits écrit par WavWriter.
inline AudioData readWav (const std::string& path)
{
    std::ifstream in (toPath (path), std::ios::binary);
    const std::vector<char> bytes ((std::istreambuf_iterator<char> (in)), {});
    const auto u = [&] (size_t at, int count) { std::uint32_t v = 0; for (int i = 0; i < count; ++i) v |= (std::uint32_t) (unsigned char) bytes.at (at + (size_t) i) << (8 * i); return v; };
    AudioData a;
    size_t at = 12;
    int channels = 0;
    while (at + 8 <= bytes.size())
    {
        const std::string tag (&bytes[at], 4);
        const auto size = u (at + 4, 4);
        if (tag == "fmt ")
        {
            channels     = (int) u (at + 10, 2);
            a.sampleRate = u (at + 12, 4);
        }
        else if (tag == "data")
        {
            for (size_t i = 0; i + (size_t) channels * 3 <= size; i += (size_t) channels * 3)
                for (int c = 0; c < channels; ++c)
                    a.channels[(size_t) c].push_back ((float) ((std::int32_t) (u (at + 8 + i + (size_t) c * 3, 3) << 8) >> 8) / 8388607.0f);
            break;
        }
        at += 8 + size;
    }
    return a;
}
} // namespace c1202::test
