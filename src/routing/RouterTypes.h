// Types échangés avec un moteur de routage, quel qu'il soit (Voicemeeter, PipeWire, JACK...).
#pragma once

#include "core/model/ConsoleState.h"
#include "core/util/FaderTaper.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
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

enum class RouterState
{
    stopped,
    engineMissing,      // Voicemeeter non installé / aucun serveur audio Linux
    engineNotRunning,
    wrongEdition,       // Voicemeeter Standard : trop peu de voies et de bus
    connecting,
    connectedNoAudio,   // paramètres accessibles, mais aucun bloc audio reçu
    running,
    error
};

// Ce que le moteur possède vraiment. Voicemeeter Banana, par exemple, n'a ni entrées 4 et 5, ni VAIO 3,
// ni bus A4, A5 et B3. Une voie absente reste utilisable par les platines et le studio ; un bus absent ne
// mène nulle part. Leurs réglages appartiennent alors à la console.
struct RouterLayout
{
    std::array<bool, kNumStrips> strips;
    RouteMask buses;

    RouterLayout() { strips.fill (true); buses.fill (true); }
    bool operator== (const RouterLayout&) const = default;
};

struct RouterStatus
{
    RouterState state = RouterState::stopped;
    std::string engineName, engineVersion;
    std::string message;        // explication destinée à l'utilisateur
    std::string licenseNotice;  // vide si sans objet
    double sampleRate = 0.0;
    int blockSize = 0;
    std::uint32_t xruns = 0;
    RouterLayout layout;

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

// --- Délais et tampons ------------------------------------------------------------------------
enum class AudioDriver { mme, wdm, ks, asio };
inline constexpr std::array<const char*, 4> kDriverNames { "MME", "WDM", "KS", "ASIO" };

// Tout ce qui retarde le son entre la console et les enceintes, et que le moteur permet de régler.
struct EngineTiming
{
    static constexpr float kMaxDelayMs = 500.0f;
    static constexpr int kMinBuffer = 128, kMaxBuffer = 2048, kUnknownBuffer = -1;

    // Délai de synchronisation, ajouté exprès à chaque sortie A1..A5. À zéro, le son sort aussitôt.
    std::array<float, kNumHardwareBuses> delayMs {};
    // Second délai, rangé dans l'égaliseur de chaque bus. On sait le lire et le remettre à zéro.
    std::array<float, kNumBuses> eqDelayMs {};
    // Taille du bloc par type de pilote, en échantillons. ASIO : 0 laisse choisir le pilote.
    std::array<int, kDriverNames.size()> buffers { kUnknownBuffer, kUnknownBuffer, kUnknownBuffer, kUnknownBuffer };
    bool exclusiveInput = false; // entrée WDM réservée à Voicemeeter
    std::optional<AudioDriver> mainDriver; // celui de A1, qui donne la taille de bloc ; vide si inconnu. Lecture seule

    bool operator== (const EngineTiming&) const = default;

    float busDelayMs (int bus) const noexcept { return eqDelayMs[(size_t) bus] + (bus < kNumHardwareBuses ? delayMs[(size_t) bus] : 0.0f); }
    float longestDelayMs() const noexcept
    {
        float longest = 0.0f;
        for (int b = 0; b < kNumBuses; ++b)
            longest = std::max (longest, busDelayMs (b));
        return longest;
    }
    void removeDelays() noexcept
    {
        delayMs.fill (0.0f);
        eqDelayMs.fill (0.0f);
    }
    // Même réactivité pour tous les pilotes, sauf ASIO : lui se règle dans son propre panneau.
    // MME, plus ancien, décroche avec un tampon aussi court que les autres : il en reçoit le double.
    void setBuffers (int samples) noexcept
    {
        buffers[(size_t) AudioDriver::mme] = std::min (kMaxBuffer, 2 * samples);
        buffers[(size_t) AudioDriver::wdm] = buffers[(size_t) AudioDriver::ks] = samples;
    }
};

// Durée d'un bloc, en millisecondes.
inline double blockMs (const RouterStatus& s) noexcept { return s.sampleRate > 0.0 ? 1000.0 * s.blockSize / s.sampleRate : 0.0; }

enum class RepairAction { none, launchEngine, launchBanana, launchPotato, showEngine, restartAudioEngine, openTimingSettings, openDownloadPage, openSystemSoundSettings };

struct DiagnosticItem
{
    enum class Severity { ok, info, warning, error };

    Severity severity = Severity::info;
    std::string title, detail;
    RepairAction action = RepairAction::none;
};
} // namespace c1202
