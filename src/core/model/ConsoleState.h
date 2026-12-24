// État complet de la console : c'est ce qu'enregistre une scène. Types valeur uniquement, sans
// aucune dépendance à l'OS ni à JUCE, donc portables entre Windows et Linux.
#pragma once

#include "ConsoleSpec.h"
#include "core/util/Decibels.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace c1202
{
// Matrice façon Voicemeeter Potato : 5 strips matériels + 3 virtuels, bus A1..A5 et B1..B3.
inline constexpr int kNumHardwareStrips = 5;
inline constexpr int kNumVirtualStrips  = 3;
inline constexpr int kNumStrips         = kNumHardwareStrips + kNumVirtualStrips;
inline constexpr int kNumHardwareBuses  = 5;
inline constexpr int kNumVirtualBuses   = 3;
inline constexpr int kNumBuses          = kNumHardwareBuses + kNumVirtualBuses;
inline constexpr int kNumFxBuses        = 4;
inline constexpr int kUnassigned        = -1;

inline constexpr std::array<const char*, kNumBuses> kBusNames { "A1", "A2", "A3", "A4", "A5", "B1", "B2", "B3" };
enum Bus : int { A1, A2, A3, A4, A5, B1, B2, B3 };

using RouteMask = std::array<bool, kNumBuses>;

// --- Rack -----------------------------------------------------------------------------------
struct PluginReference
{
    std::string format;        // "VST3" ou "VST"
    std::string name, manufacturer, version;
    std::string uid;           // identique sous Windows et Linux pour un même plugin VST3
    // Dernier chemin connu par OS : un simple indice, jamais une condition pour retrouver le plugin.
    std::string windowsPath, linuxPath;

    bool operator== (const PluginReference&) const = default;
};

struct SlotState
{
    enum class Kind { builtInFx, plugin };

    Kind kind = Kind::builtInFx;
    PluginReference plugin;    // si kind == plugin
    std::string pluginState;   // état opaque du plugin, base64
    int program = 0;           // si kind == builtInFx
    float parameter = 0.5f;
    bool bypass = false;
    float wet = 1.0f;          // 0 = signal d'origine, 1 = effet seul
    bool parallel = false;     // en parallèle avec le slot précédent, sinon en série

    bool operator== (const SlotState&) const = default;
};

struct RackState
{
    bool bypass = false;
    std::vector<SlotState> slots;

    bool operator== (const RackState&) const = default;
};

// --- Tranches -------------------------------------------------------------------------------
enum class MonoSource { left, right, sum };

struct ChannelState
{
    std::string name;
    int strip = kUnassigned;                    // strip du moteur alimentant cette voie
    MonoSource monoSource = MonoSource::left;   // voies mono
    bool usbInput = false;                      // voies stéréo : sélecteur LINE | USB

    bool pad = false, lowCut = false;
    float gainDb = spec::kGainDefaultDb;
    float eqHighDb = 0.0f, eqMidDb = 0.0f, eqLowDb = 0.0f;

    float auxDb = kOffDb;
    bool auxPreFader = true;
    std::array<float, kNumFxBuses> fxDb { kOffDb, kOffDb, kOffDb, kOffDb }; // [0] = potard FX d'origine

    float pan = 0.0f;                           // -1 (gauche) .. +1 (droite)
    float faderDb = 0.0f;
    bool mute = false, solo = false;            // extensions : absents de la console physique
    bool pfl = false;
    RouteMask routes { true, false, false, false, false, true, false, false }; // A1 + B1

    RackState preFaderInsert, postFaderInsert;

    bool operator== (const ChannelState&) const = default;
};

struct FxBusState
{
    bool on = true;
    float sendDb = 0.0f;        // FX SEND
    float returnToMixDb = 0.0f; // FX RETURN TO MIX
    float returnToAuxDb = kOffDb;
    RouteMask routes { true, false, false, false, false, true, false, false }; // destinations du retour
    RackState rack;

    bool operator== (const FxBusState&) const = default;
};

struct BusState
{
    float gainDb = 0.0f;
    bool mute = false;

    bool operator== (const BusState&) const = default;
};

struct UsbReturnState
{
    int strip = 7;              // VAIO 3
    float gainDb = 0.0f;
    bool mute = false;
    RouteMask routes { true, false, false, false, false, false, false, false };
    RackState insert;

    bool operator== (const UsbReturnState&) const = default;
};

struct MasterState
{
    bool phantom48V = false;    // témoin : aucune interface audio n'expose de commande 48 V standard
    float auxSendDb = 0.0f;
    int mainBus = A1;           // fader L MIX R
    int monitorBus = A2;        // PHONES / CTRL ROOM, reçoit aussi le PFL
    int auxBus = A3;            // sortie AUX SEND
    RackState insert;

    bool operator== (const MasterState&) const = default;
};

struct ConsoleState
{
    std::string sceneName = "Sans titre";
    std::array<ChannelState, spec::kNumChannels> channels;
    std::array<FxBusState, kNumFxBuses> fx;
    std::array<BusState, kNumBuses> buses;
    UsbReturnState usbReturn;
    MasterState master;
    bool rackBypass = false;           // bypass global de tous les racks
    bool latencyCompensation = true;

    bool operator== (const ConsoleState&) const = default;

    // Console à zéro avec l'affectation par défaut :
    // voies 1-5 = strips matériels, 7/8 = VAIO, 9/10 = AUX, retour USB = VAIO 3, voie 6 libre.
    static ConsoleState makeDefault();

    // Ramène chaque valeur dans sa plage. À appeler sur tout état venant de l'extérieur.
    void sanitise();
};
} // namespace c1202
