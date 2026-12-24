// Un « invité » de la console : les platines, le studio. Il apporte son propre son et peut capter celui
// de la console, sans être une entrée du moteur de routage.
//
// Son signal entre dans une VOIE, avant le gain et l'égaliseur : il passe donc par les VST, le fader, le
// mute et les sorties de cette voie. Quoi qu'il arrive à l'invité, le mélangeur garde la main.
#pragma once

#include "routing/IRouterAudioProcessor.h"

namespace c1202
{
// Où un invité peut envoyer son signal : les huit voies, puis le retour USB / 2-TRACK.
inline constexpr int kUsbDestination  = spec::kNumChannels;
inline constexpr int kNumDestinations = spec::kNumChannels + 1;

struct GuestMix
{
    struct Target
    {
        std::array<float*, 2> audio {}; // nul si la voie n'a pas d'entrée : l'invité ne s'y entend pas
        bool mono = false;              // voie mono : elle reçoit la somme, quel que soit son canal choisi
    };
    std::array<Target, kNumDestinations> targets;
    std::array<float*, 2> cue {}; // s'ajoute à l'écoute au casque (PFL)
    int numSamples = 0;
    double sampleRate = 0.0;

    void add (int destination, const float* left, const float* right) const noexcept
    {
        if (destination < 0 || destination >= kNumDestinations || targets[(size_t) destination].audio[0] == nullptr)
            return;
        const auto& t = targets[(size_t) destination];
        for (int i = 0; i < numSamples; ++i)
        {
            const float mono = 0.5f * (left[i] + right[i]);
            t.audio[0][i] += t.mono ? mono : left[i];
            t.audio[1][i] += t.mono ? mono : right[i];
        }
    }
};

class IConsoleGuest
{
public:
    virtual ~IConsoleGuest() = default;

    // Thread de messages, audio suspendu.
    virtual void prepare (double sampleRate, int maxBlockSize) = 0;

    // --- Thread audio, dans cet ordre pour chaque bloc ---
    virtual void beginBlock (int /*numSamples*/) noexcept {}
    // Entrée d'une voie telle qu'elle arrive, avant tout invité et tout réglage.
    virtual void captureInput (int /*channel*/, const float* /*left*/, const float* /*right*/, int /*numSamples*/) noexcept {}
    // Ajoute le signal de l'invité. Renvoie true s'il occupe l'écoute au casque.
    virtual bool render (const GuestMix&) noexcept = 0;
    // Voie après ses effets, avant son fader : ce qu'on entend en PFL.
    virtual void captureChannel (int /*channel*/, const float* /*left*/, const float* /*right*/, int /*numSamples*/) noexcept {}
    // Les huit bus, effets du master compris, avant leur fader.
    virtual void captureBuses (const BusBlock&, int /*mainBus*/) noexcept {}
};
} // namespace c1202
