#include "ParametricEq.h"

#include <charconv>
#include <cctype>
#include <vector>
#include <utility>

namespace c1202
{
namespace
{
template <typename T>
void design (dsp::BasicBiquad<T>& filter, const EqBand& b, double rate) noexcept
{
    const auto hz = (T) b.hz, gain = (T) b.gainDb, q = (T) b.q;
    switch (b.type)
    {
        case EqBand::Type::peak:      return filter.setPeak (rate, hz, gain, q);
        case EqBand::Type::lowShelf:  return filter.setLowShelf (rate, hz, gain, q);
        case EqBand::Type::highShelf: return filter.setHighShelf (rate, hz, gain, q);
        case EqBand::Type::highPass:  return filter.setHighPass (rate, hz, q);
        case EqBand::Type::lowPass:   return filter.setLowPass (rate, hz, q);
        case EqBand::Type::notch:     return filter.setNotch (rate, hz, q);
    }
}

float within (float v, float low, float high, float fallback) noexcept { return std::isfinite (v) ? std::clamp (v, low, high) : fallback; }
} // namespace

// --- Réglages -------------------------------------------------------------------------------
bool EqSettings::operator== (const EqSettings& o) const noexcept
{
    return on == o.on && preampDb == o.preampDb && numBands == o.numBands && std::equal (bands.begin(), bands.begin() + numBands, o.bands.begin());
}

bool EqSettings::addBand (const EqBand& band) noexcept
{
    if (numBands >= kMaxBands)
        return false;
    bands[(size_t) numBands++] = band;
    return true;
}

void EqSettings::sanitise() noexcept
{
    numBands = std::clamp (numBands, 0, kMaxBands);
    for (size_t i = 0; i < (size_t) numBands; ++i)
    {
        auto& b  = bands[i];
        b.type   = (EqBand::Type) std::clamp ((int) b.type, 0, EqBand::kNumTypes - 1);
        b.hz     = within (b.hz, 10.0f, 24000.0f, 1000.0f);
        b.gainDb = within (b.gainDb, -30.0f, 30.0f, 0.0f);
        b.q      = within (b.q, 0.05f, 50.0f, 0.707f);
    }
    preampDb = within (preampDb, -30.0f, 12.0f, 0.0f);
}

float EqSettings::responseDb (float hz, double sampleRate) const noexcept
{
    double db = preampDb;
    for (size_t i = 0; i < (size_t) numBands; ++i)
    {
        dsp::BasicBiquad<double> filter;
        design (filter, bands[i], sampleRate);
        db += 20.0 * std::log10 (std::max (1.0e-6, filter.magnitude (sampleRate, hz)));
    }
    return (float) db;
}

// --- Lecture d'un fichier de correction -----------------------------------------------------
std::optional<EqSettings> parseEqText (std::string_view text, std::string& message)
{
    message.clear();
    EqSettings eq;
    eq.on = true;
    bool hasPreamp = false, graphic = false;
    int ignored = 0;
    const auto refuse = [&message] (std::string why) { message = std::move (why); return std::nullopt; };

    // « 1000 », « +6.1 », « -6,1 », « 6.1dB »... Une virgule sert de point, sauf dans « 1,000 Hz ».
    const auto number = [] (std::string word, bool frequency) -> std::optional<float>
    {
        if (word.starts_with ('+'))
            word.erase (0, 1);
        const auto comma = word.find (',');
        if (comma != std::string::npos)
            word[comma] = '.';
        float v = 0.0f;
        if (std::from_chars (word.data(), word.data() + word.size(), v).ec != std::errc {})
            return std::nullopt;
        return frequency && comma != std::string::npos && v < 10.0f ? v * 1000.0f : v;
    };

    while (! text.empty())
    {
        const auto end = text.find_first_of ("\r\n");
        const auto line = text.substr (0, end);
        text.remove_prefix (end == std::string_view::npos ? text.size() : end + 1);

        // Mots en majuscules ; le nom de la commande s'arrête aux deux-points.
        std::vector<std::string> words { {} };
        for (const char c : line)
        {
            if (std::isspace ((unsigned char) c) || c == ':')
            {
                if (! words.back().empty())
                    words.emplace_back();
            }
            else if ((unsigned char) c < 128) // écarte aussi la marque d'ordre des octets
                words.back() += (char) std::toupper ((unsigned char) c);
        }
        const auto after = [&] (const char* key, bool frequency = false) -> std::optional<float>
        {
            const auto it = std::find (words.begin(), words.end(), key);
            return it == words.end() || it + 1 == words.end() ? std::nullopt : number (*(it + 1), frequency);
        };

        const auto& command = words.front();
        if (command == "PREAMP")
        {
            if (const auto v = after ("PREAMP"))
            {
                eq.preampDb += *v; // plusieurs préamplis s'additionnent, comme dans Equalizer APO
                hasPreamp = true;
            }
        }
        else if (command == "GRAPHICEQ")
            graphic = true;
        else if (command == "CHANNEL" && words.size() > 1 && words[1] != "ALL")
            return refuse ("Cette correction diffère à gauche et à droite : elle ne peut pas être reprise fidèlement.");
        else if (command == "FILTER")
        {
            const auto state = std::find_if (words.begin(), words.end(), [] (const std::string& w) { return w == "ON" || w == "OFF"; });
            if (state == words.end() || *state == "OFF" || state + 1 == words.end() || (state + 1)->empty() || *(state + 1) == "NONE")
                continue; // coupé, ou emplacement vide comme en laisse REW
            struct Name { const char* text; EqBand::Type type; };
            using enum EqBand::Type;
            static constexpr std::array<Name, 14> kNames { { { "PK", peak }, { "PEQ", peak }, { "MODAL", peak }, { "LS", lowShelf }, { "LSC", lowShelf }, { "LSQ", lowShelf }, { "HS", highShelf },
                                                             { "HSC", highShelf }, { "HSQ", highShelf }, { "HP", highPass }, { "HPQ", highPass }, { "LP", lowPass }, { "LPQ", lowPass }, { "NO", notch } } };
            const auto name = std::find_if (kNames.begin(), kNames.end(), [&] (const Name& n) { return *(state + 1) == n.text; });
            const auto hz = after ("FC", true), gain = after ("GAIN");
            const bool needsGain = name != kNames.end() && (name->type == peak || name->type == lowShelf || name->type == highShelf);
            if (name == kNames.end() || ! hz || (needsGain && ! gain))
            {
                ++ignored;
                continue;
            }
            EqBand band { name->type, *hz, gain.value_or (0.0f) };
            band.q = after ("Q").value_or (band.q);
            if (const auto octaves = after ("OCT"); octaves && *octaves > 0.0f) // largeur donnée en octaves
                band.q = std::sqrt (std::pow (2.0f, *octaves)) / (std::pow (2.0f, *octaves) - 1.0f);
            if (! eq.addBand (band)) // la moitié d'une correction sonnerait faux
                return refuse ("Trop de filtres : " + std::to_string (EqSettings::kMaxBands) + " au plus.");
        }
    }

    if (! eq.hasProfile())
        return refuse (graphic ? "C'est la version « GraphicEQ ». Prenez celle qui s'appelle « ParametricEQ »."
                               : "Aucun filtre reconnu. Il faut un fichier « ParametricEQ.txt » d'AutoEq, ou une configuration d'Equalizer APO.");
    if (ignored > 0)
        message = std::to_string (ignored) + (ignored > 1 ? " filtres n'ont pas pu être repris." : " filtre n'a pas pu être repris.");
    eq.sanitise();
    if (! hasPreamp)
    {
        // Le plus haut point de la courbe : au centre de chaque filtre, où une cloche étroite échapperait à la
        // grille, et entre eux.
        float peakDb = 0.0f;
        for (size_t i = 0; i < (size_t) eq.numBands; ++i)
            peakDb = std::max (peakDb, eq.responseDb (std::min (eq.bands[i].hz, 20000.0f)));
        constexpr int kSteps = 200;
        for (int i = 0; i <= kSteps; ++i)
            peakDb = std::max (peakDb, eq.responseDb (20.0f * std::pow (1000.0f, (float) i / kSteps)));
        eq.preampDb = std::max (-30.0f, 0.0f - peakDb);
    }
    return eq;
}

// --- Traitement -----------------------------------------------------------------------------
void ParametricEq::Chain::start (const EqSettings& wanted, double sampleRate) noexcept
{
    settings = wanted;
    gain     = std::pow (10.0, wanted.preampDb / 20.0);
    for (size_t i = 0; i < (size_t) wanted.numBands; ++i)
        for (auto& filter : filters[i])
        {
            filter.reset();
            design (filter, wanted.bands[i], sampleRate);
        }
}

double ParametricEq::Chain::process (size_t side, double x) noexcept
{
    if (! settings.isActive())
        return x;
    x *= gain;
    for (size_t i = 0; i < (size_t) settings.numBands; ++i)
        x = filters[i][side].process (x);
    return x;
}

void ParametricEq::prepare (double sampleRate) noexcept
{
    rate       = sampleRate;
    fadeLength = std::max (1, (int) (sampleRate * 0.02));
    fadeLeft   = 0;
    for (auto& chain : chains)
        chain = {};
}

void ParametricEq::process (const EqSettings& wanted, float* left, float* right, int numSamples) noexcept
{
    // Un seul fondu à la fois : ce qui change entre-temps attend la fin du précédent.
    if (fadeLeft == 0 && ! (wanted == chains[current].settings))
    {
        chains[1 - current].start (wanted, rate);
        fadeLeft = fadeLength;
    }
    if (fadeLeft == 0 && ! chains[current].settings.isActive())
        return;

    float* const io[2] { left, right };
    for (int i = 0; i < numSamples; ++i)
    {
        auto& now = chains[current];
        if (fadeLeft == 0)
        {
            for (size_t side = 0; side < 2; ++side)
                io[side][i] = (float) now.process (side, io[side][i]);
            continue;
        }
        auto& next = chains[1 - current];
        const double mix = 1.0 - (double) --fadeLeft / fadeLength;
        for (size_t side = 0; side < 2; ++side)
        {
            const double x = io[side][i], a = now.process (side, x), b = next.process (side, x);
            io[side][i] = (float) (a + (b - a) * mix);
        }
        if (fadeLeft == 0)
            current = 1 - current;
    }
}
} // namespace c1202
