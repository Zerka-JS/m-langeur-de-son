// Correction d'un casque ou d'enceintes : des filtres qui ramènent sa courbe vers un son neutre.
#pragma once

#include "DspPrimitives.h"

#include <optional>
#include <string>
#include <string_view>

namespace c1202
{
struct EqBand
{
    enum class Type { peak, lowShelf, highShelf, lowPass, highPass, notch };
    static constexpr int kNumTypes = 6;

    Type type = Type::peak;
    float hz = 1000.0f, gainDb = 0.0f, q = 0.707f;

    bool operator== (const EqBand&) const = default;
};

// Copiable octet par octet : passe tel quel au thread audio.
struct EqSettings
{
    static constexpr int kMaxBands = 32;

    bool on = false;
    float preampDb = 0.0f; // baisse le niveau d'autant que la courbe le monte, pour ne jamais saturer
    int numBands = 0;      // 0 : aucun profil
    std::array<EqBand, kMaxBands> bands {};

    bool operator== (const EqSettings&) const noexcept;
    bool hasProfile() const noexcept { return numBands > 0; }
    bool isActive() const noexcept { return on && hasProfile(); }
    bool addBand (const EqBand&) noexcept; // false si c'est plein
    void sanitise() noexcept;              // ramène chaque valeur dans sa plage

    // Effet de la correction à cette fréquence, en dB, préampli compris.
    float responseDb (float hz, double sampleRate = 48000.0) const noexcept;
};

// Lit une correction au format d'Equalizer APO : les « ParametricEQ.txt » d'AutoEq, ou un export de REW. Sans
// préampli dans le fichier, il est calculé. `message` explique un refus, ou ce qui a été laissé de côté.
std::optional<EqSettings> parseEqText (std::string_view text, std::string& message);

// Traitement stéréo, sans latence. Un changement de réglage est fondu sur 20 ms, sans clic. Tout est appelé du
// thread audio, sauf prepare().
class ParametricEq
{
public:
    void prepare (double sampleRate) noexcept;
    void process (const EqSettings& wanted, float* left, float* right, int numSamples) noexcept;

private:
    struct Chain
    {
        EqSettings settings;
        double gain = 1.0;
        std::array<std::array<dsp::BasicBiquad<double>, 2>, EqSettings::kMaxBands> filters;

        void start (const EqSettings&, double sampleRate) noexcept;
        double process (size_t side, double x) noexcept;
    };

    std::array<Chain, 2> chains;
    size_t current = 0;
    double rate = 48000.0;
    int fadeLength = 960, fadeLeft = 0; // > 0 : passage de `current` à l'autre chaîne
};
} // namespace c1202
