// Caractéristiques matérielles de la « the t.mix xmix 1202 FX USB ».
//
// Tout ce qui décrit la console physique est regroupé ici pour pouvoir être corrigé d'un seul
// endroit. Source : manuel Thomann n° 422794 (consulté par extraits). Les valeurs marquées
// [À CONFIRMER] n'ont pas pu être vérifiées sur le manuel complet.
#pragma once

#include <array>

namespace c1202::spec
{
// --- Topologie -----------------------------------------------------------------------------
// « 10-channel mixer » : 6 voies mono (MIC/LINE) + 2 voies stéréo (LINE | USB).
inline constexpr int kNumMonoChannels   = 6;
inline constexpr int kNumStereoChannels = 2;
inline constexpr int kNumChannels       = kNumMonoChannels + kNumStereoChannels;

inline constexpr std::array<const char*, kNumChannels> kChannelNames {
    "1", "2", "3", "4", "5", "6", "7/8", "9/10"
};

inline constexpr bool isStereoChannel (int channel) noexcept { return channel >= kNumMonoChannels; }

// --- Étage d'entrée ------------------------------------------------------------------------
// Le gain matériel couvre 44 dB (micro -16..-60 dB, ligne -10..+34 dB). Côté logiciel le signal
// arrive déjà au niveau ligne : on reprend donc la course « ligne ».
inline constexpr float kGainMinDb     = -10.0f;
inline constexpr float kGainMaxDb     =  34.0f;
inline constexpr float kGainDefaultDb =   0.0f;
inline constexpr float kPadDb         = -20.0f;   // [À CONFIRMER] valeur usuelle
inline constexpr float kLowCutHz      =  80.0f;

// --- Égaliseur -----------------------------------------------------------------------------
// Voies mono : 3 bandes. Voies stéréo : 2 bandes (HIGH et LOW seulement).
inline constexpr float kEqRangeDb  = 10.0f;
inline constexpr float kEqHighHz   = 12000.0f;    // plateau
inline constexpr float kEqMidHz    = 1000.0f;     // cloche ; 1 kHz d'après la fiche du modèle frère
inline constexpr float kEqLowHz    = 80.0f;       // plateau
inline constexpr float kEqMidQ     = 0.7f;        // [À CONFIRMER]

// --- Section effets ------------------------------------------------------------------------
// 16 effets annoncés : 2 halls, 2 rooms, 2 plates, 1 spring, 2 delays, 2 chorus, flanger, phaser,
// gated reverb, flanger + reverb, vocal echo. L'ORDRE de la sérigraphie est [À CONFIRMER].
inline constexpr int kNumPrograms = 16;
inline constexpr std::array<const char*, kNumPrograms> kProgramNames {
    "HALL 1",   "HALL 2",   "ROOM 1",  "ROOM 2",   "PLATE 1",   "PLATE 2",  "SPRING",      "DELAY 1",
    "DELAY 2",  "CHORUS 1", "CHORUS 2", "FLANGER", "PHASER",    "GATED REV", "FLANGER+REV", "VOCAL ECHO"
};

// --- Afficheur -----------------------------------------------------------------------------
// Deux chaînes de 12 LED (relevé sur la variante FXMP). Seuils en dBFS.  [À CONFIRMER]
inline constexpr int kNumMeterLeds = 12;
inline constexpr std::array<float, kNumMeterLeds> kMeterThresholdsDb {
    -48.0f, -40.0f, -34.0f, -28.0f, -23.0f, -18.0f, -14.0f, -10.0f, -7.0f, -4.0f, -2.0f, -0.5f
};
inline constexpr int kFirstYellowLed = 7;
inline constexpr int kFirstRedLed    = 10;
inline constexpr float kPeakLedDb    = -3.0f;     // [À CONFIRMER]
} // namespace c1202::spec
