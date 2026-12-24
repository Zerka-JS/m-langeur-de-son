// Types échangés avec un moteur de routage, quel qu'il soit (Voicemeeter, PipeWire, JACK...).
#pragma once

#include "core/model/ConsoleState.h"
#include "core/util/FaderTaper.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace c1202
{
struct StripParams
{
    float gainDb = 0.0f; // kFaderMinDb..kFaderMaxDb
    bool mute = false, solo = false;
    RouteMask routes {};

    bool operator== (const StripParams&) const = default;
};

struct RouterParams
{
    std::array<StripParams, kNumStrips> strips;
    std::array<BusState, kNumBuses> buses;

    bool operator== (const RouterParams&) const = default;
};

struct StereoLevel { float left = 0.0f, right = 0.0f; }; // crête linéaire

struct RouterLevels
{
    std::array<StereoLevel, kNumStrips> strips; // après fader et mute
    std::array<StereoLevel, kNumBuses> buses;
};

// Ce que le moteur connecté offre parmi les 8 strips et 8 bus de la console. Tout, sauf avec
// Voicemeeter Banana. Un strip ou un bus absent garde ses réglages dans la scène, sans effet.
struct RouterLayout
{
    std::array<bool, kNumStrips> strips { true, true, true, true, true, true, true, true };
    std::array<bool, kNumBuses> buses { true, true, true, true, true, true, true, true };

    bool hasStrip (int s) const noexcept { return s != kUnassigned && strips[(size_t) s]; }
    bool hasBus (int b) const noexcept { return b != kUnassigned && buses[(size_t) b]; }
    bool operator== (const RouterLayout&) const = default;
};

// Voicemeeter Banana : 3 entrées matérielles, VAIO et AUX ; bus A1 à A3, B1 et B2.
inline constexpr RouterLayout kBananaLayout { { true, true, true, false, false, true, true, false },
                                              { true, true, true, false, false, true, true, false } };

enum class RouterState
{
    stopped,
    engineMissing,      // Voicemeeter non installé / aucun serveur audio Linux
    engineNotRunning,
    wrongEdition,       // Voicemeeter Standard
    connecting,
    connectedNoAudio,   // paramètres accessibles, mais aucun bloc audio reçu
    running,
    error
};

struct RouterStatus
{
    RouterState state = RouterState::stopped;
    std::string engineName, engineVersion;
    std::string message;        // explication destinée à l'utilisateur
    std::string licenseNotice;  // vide si sans objet
    RouterLayout layout;
    double sampleRate = 0.0;
    int blockSize = 0;
    std::uint32_t xruns = 0;

    bool isConnected() const noexcept { return state == RouterState::running || state == RouterState::connectedNoAudio; }
};

struct RouterCapabilities
{
    // false : le moteur possède déjà des réglages propres (Voicemeeter) et fait foi à la connexion.
    // true  : c'est la console qui lui impose les siens (graphe PipeWire que nous créons).
    bool consoleOwnsMix = false;
    bool providesVirtualDevices = false; // visibles par les autres applications
    bool canAssignDevices = false;
};

struct AudioDevice
{
    std::string id;    // identifiant stable, propre au moteur
    std::string name;
    bool isInput = false;
};

// Choix des périphériques physiques : propre à la machine, jamais enregistré dans une scène.
// Une chaîne vide signifie « choix automatique » pour l'entrée 1 et A1, « aucun » ailleurs.
struct DeviceAssignments
{
    std::array<std::string, kNumHardwareStrips> inputs;
    std::array<std::string, kNumHardwareBuses> outputs;

    bool operator== (const DeviceAssignments&) const = default;
};

enum class RepairAction
{
    none,
    launchEngine, launchPotato, launchBanana, showEngine, restartAudioEngine, // faites par le moteur
    openPotatoPage, openBananaPage, openSystemSoundSettings                   // faites par l'application
};

struct DiagnosticItem
{
    enum class Severity { ok, info, warning, error };

    Severity severity = Severity::info;
    std::string title, detail;
    RepairAction action = RepairAction::none;
};
} // namespace c1202
