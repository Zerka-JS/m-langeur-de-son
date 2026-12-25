// Moteur sans matériel ni serveur audio, pour les tests et l'option --demo (développement de l'UI).
// Il n'est jamais choisi automatiquement : il ne remplace pas Voicemeeter ou PipeWire.
#pragma once

#include "routing/IAudioRouterBackend.h"
#include "routing/RouterMixEngine.h"

#include <thread>

namespace c1202
{
class SimulatedBackend final : public IAudioRouterBackend
{
public:
    explicit SimulatedBackend (RouterLayout = {});
    ~SimulatedBackend() override { stop(); }

    RouterCapabilities capabilities() const override { return { true, false, false }; }
    void start (IRouterAudioProcessor&) override;
    void stop() override;
    RouterStatus status() const override;
    std::uint32_t connectionCount() const override { return running ? 1u : 0u; }

    RouterParams params() const override { return mix.params(); }
    void setStripGain (int s, float db) override { mix.edit ([=] (RouterParams& p) { p.strips[(size_t) s].gainDb = db; }); }
    void setStripMute (int s, bool v) override { mix.edit ([=] (RouterParams& p) { p.strips[(size_t) s].mute = v; }); }
    void setStripSolo (int s, bool v) override { mix.edit ([=] (RouterParams& p) { p.strips[(size_t) s].solo = v; }); }
    void setRoute (int s, int b, bool v) override { mix.edit ([=] (RouterParams& p) { p.strips[(size_t) s].routes[(size_t) b] = v; }); }
    void setBusGain (int b, float db) override { mix.edit ([=] (RouterParams& p) { p.buses[(size_t) b].gainDb = db; }); }
    void setBusMute (int b, bool v) override { mix.edit ([=] (RouterParams& p) { p.buses[(size_t) b].mute = v; }); }
    RouterLevels readLevels() override { return mix.readLevels(); }

    std::vector<AudioDevice> devices() const override { return {}; }
    DeviceAssignments deviceAssignments() const override { return {}; }
    void setDeviceAssignments (const DeviceAssignments&) override {}
    // Les délais ne sont que retenus ; le tampon, lui, donne vraiment la taille des blocs.
    std::optional<EngineTiming> timing() const override { return delays; }
    void setTiming (const EngineTiming& t) override
    {
        delays = t;
        block  = std::clamp (t.buffers[(size_t) AudioDriver::wdm], EngineTiming::kMinBuffer, EngineTiming::kMaxBuffer);
    }
    EngineDevices devicesInUse() const override { return running ? used : EngineDevices {}; }
    void selectDriver (bool isInput, int index, AudioDriver d) override { (isInput ? used.inputs[(size_t) index] : used.outputs[(size_t) index]).driver = d; }
    std::vector<DiagnosticItem> diagnose() override;
    bool repair (RepairAction) override { return false; }

private:
    void run (std::stop_token);

    const RouterLayout layout;
    EngineTiming delays; // thread de messages
    EngineDevices used;  // cartes imaginaires, pour voir l'interface comme avec un vrai moteur
    std::atomic<int> block { 512 };
    RouterMixEngine mix;
    std::jthread thread;
    std::atomic<bool> running { false };
};
} // namespace c1202
