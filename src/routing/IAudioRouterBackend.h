// Moteur de routage tournant « en arrière-plan ». La console et l'UI ne connaissent que ceci.
//
//   Windows : VoicemeeterBackend     (Voicemeeter Banana ou Potato, API Remote officielle)
//   Linux   : PipeWireJackBackend    (graphe PipeWire natif, repli sur JACK)
//   Tests   : SimulatedBackend
//
// Contrat de threads : toutes les méthodes s'appellent depuis le thread de messages et ne bloquent
// pas sur le moteur, sauf start(), stop() et diagnose(). Aucun rappel n'est émis : l'appelant
// interroge le moteur à son rythme (status(), params(), readLevels()).
#pragma once

#include "routing/IRouterAudioProcessor.h"

#include <memory>

namespace c1202
{
class IAudioRouterBackend
{
public:
    virtual ~IAudioRouterBackend() = default;

    virtual RouterCapabilities capabilities() const = 0;

    // --- Cycle de vie : connexion et reconnexion sont gérées en interne jusqu'à stop() ---
    virtual void start (IRouterAudioProcessor& processor) = 0;
    virtual void stop() = 0;
    virtual RouterStatus status() const = 0;

    // Incrémenté à chaque (re)connexion au moteur, pour déclencher la synchronisation initiale.
    virtual std::uint32_t connectionCount() const = 0;

    // --- Paramètres ---
    // Dernier état connu du moteur, y compris ce qui a été changé ailleurs que dans la console.
    virtual RouterParams params() const = 0;
    virtual void setStripGain (int strip, float db) = 0;
    virtual void setStripMute (int strip, bool) = 0;
    virtual void setStripSolo (int strip, bool) = 0;
    virtual void setRoute (int strip, int bus, bool) = 0;
    virtual void setBusGain (int bus, float db) = 0;
    virtual void setBusMute (int bus, bool) = 0;

    // Crêtes depuis la lecture précédente.
    virtual RouterLevels readLevels() = 0;

    // --- Périphériques ---
    virtual std::vector<AudioDevice> devices() const = 0;
    virtual DeviceAssignments deviceAssignments() const = 0;
    virtual void setDeviceAssignments (const DeviceAssignments&) = 0;

    // --- Délais et tampons ---
    // Vide si le moteur ne permet pas de les régler, ou n'est pas connecté.
    virtual std::optional<EngineTiming> timing() const { return std::nullopt; }
    virtual void setTiming (const EngineTiming&) {}
    // Les cartes en service. Changer de pilote garde la carte.
    virtual EngineDevices devicesInUse() const { return {}; }
    virtual void selectDriver (bool /*isInput*/, int /*index*/, AudioDriver) {}

    // --- Assistant de diagnostic ---
    virtual std::vector<DiagnosticItem> diagnose() = 0;
    // Renvoie false si l'action doit être réalisée par l'application (ouvrir une page web...).
    virtual bool repair (RepairAction) = 0;
};

// Moteur natif de la plateforme courante.
std::unique_ptr<IAudioRouterBackend> createPlatformBackend();
} // namespace c1202
