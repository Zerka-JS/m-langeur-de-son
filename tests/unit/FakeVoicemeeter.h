// Faux Voicemeeter : reproduit le comportement documenté de l'API Remote (paramètres nommés, drapeau
// « dirty », retard de prise en compte des écritures, callbacks audio), sans aucun code de VB-Audio.
#pragma once

#include "routing/voicemeeter/VmrApi.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace c1202::test
{
class FakeVoicemeeter
{
public:
    FakeVoicemeeter();
    ~FakeVoicemeeter();

    std::function<std::unique_ptr<vmr::ILibrary> (std::string&)> loader();

    // --- Ce que ferait l'utilisateur ---
    void launch (int edition = vmr::editionPotato);
    void quit();
    void userChanges (const std::string& name, float value); // geste dans la fenêtre de Voicemeeter
    void choosesDevice (const std::string& stripOrBus, const std::string& name); // « Bus[0] »
    bool has (const std::string& name); // paramètre connu de l'édition lancée

    // --- Observation ---
    float value (const std::string& name);
    int writeCount (const std::string& name);

    // Fait passer un bloc audio. Comme le vrai, il fournit toujours 34 entrées et 64 sorties ; Banana n'emploie
    // que les 22 et 40 premières.
    void runAudio (int samples = 256, int sampleRate = 48000);
    // Le même, mais en mélangeant comme lui : faders, mutes, solos et routes, de l'insert d'entrée à celui de sortie.
    void runMixedAudio (int samples = 256, int sampleRate = 48000);
    void sendCommand (vmr::CallbackCommand);

    std::vector<std::vector<float>> strips { 34, std::vector<float> (4096, 0.0f) };
    std::vector<std::vector<float>> stripsOut { 34, std::vector<float> (4096, 0.0f) };
    std::vector<std::vector<float>> buses { 64, std::vector<float> (4096, 0.0f) };
    std::vector<std::vector<float>> busesOut { 64, std::vector<float> (4096, 0.0f) };

    std::atomic<bool> installed { true }, running { false }, otherAppUsesInserts { false };
    std::atomic<int> edition { vmr::editionPotato }, launchedType { 0 }, logins { 0 }, logouts { 0 }, launches { 0 }, starts { 0 };
    std::atomic<bool> callbackActive { false };

    // Interne, public pour les fonctions C.
    std::mutex mutex;
    struct Parameter { float value = 0.0f, previous = 0.0f; int staleReads = 0, writes = 0; };
    std::map<std::string, Parameter> parameters;
    std::map<std::string, std::string> strings;
    std::map<std::string, std::string> deviceNames { { "Bus[0].device.name", "Haut-parleurs (Périphérique audio)" } };
    enum DeviceType { mme = 1, wdm = 3, ks = 4, asio = 5 }; // valeurs de l'API
    using Devices = std::vector<std::pair<int, std::string>>;
    Devices inputDevices { { wdm, "Micro USB" } }, outputDevices { { wdm, "Voicemeeter Input (été)" } }; // à poser avant launch()
    bool dirty = false;
    vmr::AudioCallback callback = nullptr;
    void* callbackUser = nullptr;
    vmr::Functions functions;
    static FakeVoicemeeter* instance;

private:
    void addParameters (int edition);
    void passBlock (int samples, int sampleRate, bool mixing);
    void mixStrips (int samples);
};
} // namespace c1202::test
