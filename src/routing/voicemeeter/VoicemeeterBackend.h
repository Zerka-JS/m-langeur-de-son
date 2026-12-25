// Windows : pilotage de Voicemeeter Banana ou Potato par son API Remote officielle.
//
// La console compte toujours huit voies et huit bus, ceux de Potato. Banana en a cinq et cinq : les voies
// qui lui manquent sont mélangées ici, pour que les platines et le studio puissent s'en servir quand même.
#pragma once

#include "VoicemeeterLayout.h"
#include "routing/IAudioRouterBackend.h"
#include "routing/StripFader.h"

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

    std::optional<EngineTiming> timing() const override;
    void setTiming (const EngineTiming&) override;
    EngineDevices devicesInUse() const override;
    void selectDriver (bool isInput, int index, AudioDriver) override;

    std::vector<DiagnosticItem> diagnose() override;
    bool repair (RepairAction) override;

private:
    using Clock = std::chrono::steady_clock;

    // Un paramètre du moteur et sa place dans RouterParams. Son nom dans l'API dépend de l'édition ; il est
    // vide si elle ne l'a pas, et le réglage ne vaut alors que pour nous.
    struct Binding
    {
        std::string name;
        std::function<float (const RouterParams&)> get;
        std::function<void (RouterParams&, float)> set;
        float tolerance = 0.0f;
        Clock::time_point lastWrite {}; // thread de scrutation uniquement
    };
    enum StripParam : size_t { stripGain, stripMute, stripSolo, stripRoute, stripParamCount = stripRoute + kNumBuses };
    enum BusParam : size_t { busGain, busMute, busParamCount };
    static constexpr size_t indexOf (int strip, size_t param) { return (size_t) strip * stripParamCount + param; }
    static constexpr size_t indexOfBus (int bus, BusParam param) { return kNumStrips * stripParamCount + (size_t) bus * busParamCount + param; }

    void run (std::stop_token);
    bool connect();     // Voicemeeter vient de répondre
    void disconnect (RouterState, std::string message);
    void launch (vmr::Long edition);
    void nameBindings();
    void startAudio();
    void superviseAudio();
    void flushWrites();
    void readParameters (bool initial);
    void readTiming();
    void readDevices();
    void readDevicesInUse();
    DevicePath findPath (bool isInput, size_t index, const std::string& name) const; // sous le verrou
    void pollLevels();
    void updateRealtime(); // réglages lus par le thread audio
    void setStatus (RouterState, std::string message);
    void queueWrite (size_t binding, float value);

    static vmr::Long C1202_VMR_CALL audioCallback (void* user, vmr::Long command, void* data, vmr::Long extra);
    void handleAudio (vmr::Long command, void* data) noexcept;
    void processInputs (vmr::AudioBuffer&, const VoicemeeterLayout&, IRouterAudioProcessor&) noexcept;
    void processOutputs (vmr::AudioBuffer&, const VoicemeeterLayout&, IRouterAudioProcessor&) noexcept;

    LibraryLoader load;
    std::unique_ptr<vmr::ILibrary> library; // thread de scrutation
    const vmr::Functions* api = nullptr;
    std::vector<Binding> bindings; // noms changés à la connexion, sous le verrou
    std::atomic<const VoicemeeterLayout*> layout { nullptr }; // édition connectée
    std::atomic<IRouterAudioProcessor*> processor { nullptr };

    mutable std::mutex mutex; // protège tout ce qui suit
    RouterStatus currentStatus;
    RouterParams known;
    RouterLevels levels;
    std::map<size_t, float> pendingFloats; // par numéro de Binding ; la dernière valeur l'emporte
    std::vector<AudioDevice> deviceList;
    DeviceAssignments assigned;
    std::array<bool, kNumHardwareStrips> inputChosen {}; // choix pas encore transmis à Voicemeeter
    std::array<bool, kNumHardwareBuses> outputChosen {};
    std::optional<EngineTiming> knownTiming;
    std::map<std::string, float> pendingOptions;
    EngineDevices used;
    std::map<std::string, std::string> pendingDevices; // paramètre de l'API et nom du périphérique
    std::array<std::string, kNumHardwareStrips> inputPicked;   // identifiants choisis ici, avec leur pilote
    std::array<std::string, kNumHardwareBuses> outputPicked;
    std::string audioProblem;
    vmr::Long launchRequested = 0; // édition
    bool showRequested = false, restartRequested = false;

    // Vers et depuis le callback audio.
    std::array<std::atomic<float>, kNumStrips> rtFader {};
    std::array<std::atomic<bool>, kNumStrips> rtAudible {};
    std::array<std::atomic<std::uint32_t>, kNumStrips> rtRoutes {}; // un bit par bus
    std::array<std::atomic<bool>, kNumStrips> rtHushed {}; // voie de Voicemeeter à taire : solo sur une voie qu'il ignore
    std::atomic<std::uint64_t> audioBlocks { 0 };
    std::atomic<int> audioRate { 0 }, audioBlock { 0 };
    std::atomic<bool> audioChanged { false };

    std::atomic<std::uint32_t> connections { 0 };
    // Voies et bus absents de l'édition : le son y passe par nos propres tampons. Thread audio.
    static constexpr int kMaxBlock = 4096;
    using Scratch = std::array<std::array<float, kMaxBlock>, 2>;
    std::vector<Scratch> localStrips { (size_t) kNumStrips }, localBuses { (size_t) kNumBuses };
    std::array<StripFader, kNumStrips> localFaders;
    std::array<dsp::Smoothed, kNumStrips> hush;
    double faderRate = 0.0;
    bool stripsDone = false; // processInputs() a rempli localStrips pour ce bloc

    std::uint64_t lastSeenBlocks = 0;
    Clock::time_point lastAudioProgress {}, lastAudioStart {}, lastTimingRead {}, lastTimingWrite {}, lastDeviceWrite {};
    std::optional<Clock::time_point> restartAt; // les nouveaux tampons demandent de relancer le moteur
    bool callbackRegistered = false;
    std::jthread thread;
};
} // namespace c1202
