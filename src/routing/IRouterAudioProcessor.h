// Les deux points d'insertion audio, identiques sous Windows et Linux.
//
//   entrées ─► processStrips() ─► fader, mute, solo, routes (moteur) ─► processBuses() ─► sorties
//
// Pour chaque bloc, processStrips() est appelé avant processBuses(), sur le même thread temps réel.
#pragma once

#include "routing/RouterTypes.h"

namespace c1202
{
// Les canaux d'un strip ou d'un bus absent du moteur (voir RouterLayout) sont nuls.
struct StripBlock
{
    std::array<std::array<float*, 2>, kNumStrips> channels {}; // modifié sur place
    std::array<float, kNumStrips> faderGain {};                // gain linéaire que le moteur appliquera ensuite
    std::array<bool, kNumStrips> audible {};                   // faux si muet ou exclu par un solo
    int numSamples = 0;
    double sampleRate = 0.0;
};

struct BusBlock
{
    std::array<std::array<float*, 2>, kNumBuses> channels {}; // modifié sur place, avant le gain du bus
    int numSamples = 0;
    double sampleRate = 0.0;
};

class IRouterAudioProcessor
{
public:
    virtual ~IRouterAudioProcessor() = default;

    // Thread temps réel : ni allocation, ni verrou, ni appel système.
    virtual void processStrips (const StripBlock&) noexcept = 0;
    virtual void processBuses (const BusBlock&) noexcept = 0;
};

// Règle de solo commune : dès qu'un strip est en solo, les autres se taisent.
inline std::array<bool, kNumStrips> audibleStrips (const std::array<StripParams, kNumStrips>& strips) noexcept
{
    bool anySolo = false;
    for (const auto& s : strips)
        anySolo = anySolo || s.solo;

    std::array<bool, kNumStrips> result {};
    for (size_t i = 0; i < strips.size(); ++i)
        result[i] = ! strips[i].mute && (! anySolo || strips[i].solo);
    return result;
}

// Le minimum du fader est traité comme une coupure.
inline float faderGain (float db) noexcept { return dbToGain (db, kFaderMinDb); }
} // namespace c1202
