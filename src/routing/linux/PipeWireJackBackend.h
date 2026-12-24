// Linux : reproduit en arrière-plan la logique de Voicemeeter Potato sur un serveur audio natif.
//
//   5 entrées physiques ─┐                                     ┌─ A1..A5 : sorties physiques
//   3 entrées virtuelles ┴► RouterMixEngine (dans ce processus) ┴─ B1..B3 : micros virtuels
//
// Rien n'est installé ni modifié dans la configuration du système : les périphériques virtuels
// appartiennent à la connexion et disparaissent avec elle, même après un plantage.
#pragma once

#include "routing/IAudioRouterBackend.h"
#include "routing/linux/AudioGraph.h"

#include <mutex>
#include <thread>

namespace c1202
{
class PipeWireJackBackend final : public IAudioRouterBackend
{
public:
    PipeWireJackBackend() = default;
    ~PipeWireJackBackend() override { stop(); }

    RouterCapabilities capabilities() const override;
    void start (IRouterAudioProcessor&) override;
    void stop() override;
    RouterStatus status() const override;
    std::uint32_t connectionCount() const override { return connections.load(); }

    // Le mixeur est dans notre processus : l'effet est immédiat, connecté ou non.
    RouterParams params() const override { return mix.params(); }
    void setStripGain (int s, float db) override { mix.edit ([=] (RouterParams& p) { p.strips[(size_t) s].gainDb = db; }); }
    void setStripMute (int s, bool v) override { mix.edit ([=] (RouterParams& p) { p.strips[(size_t) s].mute = v; }); }
    void setStripSolo (int s, bool v) override { mix.edit ([=] (RouterParams& p) { p.strips[(size_t) s].solo = v; }); }
    void setRoute (int s, int b, bool v) override { mix.edit ([=] (RouterParams& p) { p.strips[(size_t) s].routes[(size_t) b] = v; }); }
    void setBusGain (int b, float db) override { mix.edit ([=] (RouterParams& p) { p.buses[(size_t) b].gainDb = db; }); }
    void setBusMute (int b, bool v) override { mix.edit ([=] (RouterParams& p) { p.buses[(size_t) b].mute = v; }); }
    RouterLevels readLevels() override { return mix.readLevels(); }

    std::vector<AudioDevice> devices() const override;
    DeviceAssignments deviceAssignments() const override;
    void setDeviceAssignments (const DeviceAssignments&) override;

    std::vector<DiagnosticItem> diagnose() override;
    bool repair (RepairAction) override;

private:
    void run (std::stop_token);
    std::shared_ptr<linuxaudio::AudioGraph> tryOpen (std::string& error);
    void setStatus (RouterState, std::string message);

    RouterMixEngine mix;
    mutable std::mutex mutex; // protège les membres suivants
    std::shared_ptr<linuxaudio::AudioGraph> graph;
    RouterStatus currentStatus;
    DeviceAssignments assignments;
    bool startServicesRequested = false;

    std::atomic<std::uint32_t> connections { 0 };
    std::jthread thread;
};
} // namespace c1202
