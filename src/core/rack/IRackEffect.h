#pragma once

#include <string>

namespace c1202
{
// Effet stéréo hébergé dans un slot : plugin VST ou effet interne.
class IRackEffect
{
public:
    virtual ~IRackEffect() = default;

    virtual std::string name() const = 0;

    // Thread de messages, traitement audio suspendu.
    virtual void prepare (double sampleRate, int maxBlockSize) = 0;

    // Thread audio. Le résultat remplace l'entrée ; le mixage dry/wet est fait par le slot.
    virtual void process (float* const* stereo, int numSamples) noexcept = 0;

    // Tout thread.
    virtual int latencySamples() const noexcept = 0;

    // Thread de messages : état opaque à enregistrer dans la scène (base64 pour un plugin).
    virtual std::string saveState() { return {}; }
};
} // namespace c1202
