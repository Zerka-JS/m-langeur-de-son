// Ce qu'on tire d'un fichier audio au chargement : forme d'onde, tempo, grille de temps et niveau.
#pragma once

#include "AudioData.h"

#include <atomic>
#include <vector>

namespace c1202
{
// Une tranche de la forme d'onde. Les trois bandes donnent sa couleur : on repère une grosse caisse ou
// un break d'un coup d'œil.
struct WaveBin
{
    std::int8_t low = 0, high = 0;               // extrêmes du signal, -127..127
    std::uint8_t bass = 0, medium = 0, treble = 0; // énergie par bande, 0..255
};

struct AudioAnalysis
{
    static constexpr int kBinSize = 256; // échantillons par tranche

    std::vector<WaveBin> bins;
    double bpm = 0.0;        // 0 : pas de pulsation nette
    double firstBeat = 0.0;  // secondes, premier temps de la grille
    float peak = 0.0f;       // crête linéaire
    float loudnessDb = -100.0f; // niveau RMS des passages les plus forts
};

// Plage des tempos proposés. Au-delà (drum and bass...), la moitié est trouvée ; un bouton double.
inline constexpr double kMinBpm = 70.0, kMaxBpm = 180.0;

AudioAnalysis analyseAudio (const AudioData&, const std::atomic<bool>* cancelled = nullptr);
} // namespace c1202
