// Ce que PipeWireJackBackend attend d'un serveur audio Linux. Deux réalisations : PipeWire natif
// et JACK. Le mixage, lui, est commun (RouterMixEngine).
#pragma once

#include "routing/RouterMixEngine.h"

#include <memory>
#include <string>
#include <vector>

namespace c1202::linuxaudio
{
class AudioGraph
{
public:
    virtual ~AudioGraph() = default;

    // Se connecte, crée les nœuds et lance le traitement. Bloque au plus quelques secondes.
    virtual bool open (RouterMixEngine& mix, std::string& error) = 0;
    virtual bool isAlive() const = 0; // false dès que le serveur a disparu

    virtual std::string engineName() const = 0;
    virtual std::string engineVersion() const = 0;
    virtual bool providesVirtualDevices() const = 0;

    virtual std::vector<AudioDevice> devices() const = 0;
    // Établit les liaisons, puis les maintient quand des périphériques apparaissent ou disparaissent.
    virtual void setAssignments (const DeviceAssignments&) = 0;
    virtual std::uint32_t xruns() const = 0;
};

std::unique_ptr<AudioGraph> createPipeWireGraph(); // nullptr si compilé sans libpipewire
std::unique_ptr<AudioGraph> createJackGraph();     // nullptr si libjack est absente du système

// Noms visibles dans les réglages de son du bureau.
inline constexpr std::array<const char*, kNumVirtualStrips> kVirtualInputLabels {
    "Console 1202 - Entrée virtuelle (VAIO)", "Console 1202 - Entrée AUX", "Console 1202 - Entrée VAIO3 / USB"
};
inline constexpr std::array<const char*, kNumVirtualBuses> kVirtualOutputLabels {
    "Console 1202 - Sortie B1", "Console 1202 - Sortie B2", "Console 1202 - Sortie B3"
};
} // namespace c1202::linuxaudio
