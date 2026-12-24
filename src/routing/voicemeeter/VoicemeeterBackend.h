// Windows : pilotage de Voicemeeter Banana ou Potato par son API Remote officielle. L'édition est
// reconnue à la connexion, et peut changer pendant que l'application tourne.
#pragma once

#include "VmrApi.h"
#include "routing/IAudioRouterBackend.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace c1202
{
class VoicemeeterBackend final : public IAudioRouterBackend
{
public:
    using LibraryLoader = std::function<std::unique_ptr<vmr::ILibrary> (std::string& error)>;

    explicit VoicemeeterBackend (LibraryLoader loader = vmr::loadInstalledLibrary);
    ~VoicemeeterBackend() override;

    // Voicemeeter garde ses propres réglages : il fait foi au moment de la connexion.
    RouterCapabilities capabilities() const override { return { false, true, true }; }
    void start (IRouterAudioProcessor&) override;
    void stop() override;
    RouterStatus status() const override;
    std::uint32_t connectionCount() const override { return connections.load(); }

    RouterParams params() const override;
    void setStripGain (int strip, float db) override;
    void setStripMute (int strip, bool) override;
    void setStripSolo (int strip, bool) override;
    void setRoute (int strip, int bus, bool) override;
    void setBusGain (int bus, float db) override;
    void setBusMute (int bus, bool) override;
    RouterLevels readLevels() override;

    std::vector<AudioDevice> devices() const override;
    DeviceAssignments deviceAssignments() const override;
    void setDeviceAssignments (const DeviceAssignments&) override;

    std::vector<DiagnosticItem> diagnose() override;
    bool repair (RepairAction) override;

private:
    using Clock = std::chrono::steady_clock;
    struct Edition;

    // Un paramètre du moteur : son nom dans l'API et sa place dans RouterParams.
    struct Binding
    {
        std::string name;
        std::function<float (const RouterParams&)> get;
        std::function<void (RouterParams&, float)> set;
        float tolerance = 0.0f;
        Clock::time_point lastWrite {}; // thread de scrutation uniquement
    };

    void run (std::stop_token);
    bool connect();     // Voicemeeter vient de répondre
    void use (const Edition*);
    void disconnect (RouterState, std::string message);
    void startAudio();
    void superviseAudio();
    void flushWrites();
    void readParameters (bool initial);
    void readDevices();
    void pollLevels();
    void setStatus (RouterState, std::string message);
    void writeStrip (int strip, const char* parameter, float value);
    void writeBus (int bus, const char* parameter, float value);
    void queueWrite (std::string name, float value); // mutex déjà pris

    static vmr::Long C1202_VMR_CALL audioCallback (void* user, vmr::Long command, void* data, vmr::Long extra);
    void handleAudio (vmr::Long command, void* data) noexcept;

    LibraryLoader load;
    std::unique_ptr<vmr::ILibrary> library; // thread de scrutation
    const vmr::Functions* api = nullptr;
    std::atomic<const Edition*> edition { nullptr }; // nul tant qu'aucune édition utilisable n'est connue
    std::vector<Binding> bindings;                   // modifié par le thread de scrutation, sous mutex
    std::atomic<IRouterAudioProcessor*> processor { nullptr };

    mutable std::mutex mutex; // protège tout ce qui suit
    RouterStatus currentStatus;
    RouterParams known;
    RouterLevels levels;
    std::map<std::string, float> pendingFloats; // la dernière valeur l'emporte
    std::map<std::pair<bool, int>, std::string> pendingDevices; // (entrée ?, numéro) → identifiant
    std::vector<AudioDevice> deviceList;
    DeviceAssignments assigned;
    std::string audioProblem, a1Device;
    vmr::Long launchRequested = 0; // édition à lancer
    bool showRequested = false, restartRequested = false;

    // Vers et depuis le callback audio.
    std::array<std::atomic<float>, kNumStrips> rtFader {};
    std::array<std::atomic<bool>, kNumStrips> rtAudible {};
    std::atomic<std::uint64_t> audioBlocks { 0 };
    std::atomic<int> audioRate { 0 }, audioBlock { 0 };
    std::atomic<bool> audioChanged { false };

    std::atomic<std::uint32_t> connections { 0 };
    std::uint64_t lastSeenBlocks = 0;
    Clock::time_point lastAudioProgress {}, lastAudioStart {};
    bool callbackRegistered = false;
    std::jthread thread;
};
} // namespace c1202
