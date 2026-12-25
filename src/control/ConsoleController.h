// Chef d'orchestre, sur le thread de messages : relie l'état de la console, le moteur audio, les
// racks et le moteur de routage. L'UI ne parle qu'à lui.
#pragma once

#include "core/dsp/ConsoleEngine.h"
#include "core/dsp/MultiFx.h"
#include "routing/IAudioRouterBackend.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace c1202
{
struct RackId
{
    enum class Kind { channelPre, channelPost, usbReturn, fx, master };
    Kind kind = Kind::fx;
    int index = 0;

    bool operator== (const RackId&) const = default;
};

std::vector<RackId> allRacks();

// Charge les plugins. Séparé pour que cette couche, et ses tests, ignorent JUCE.
class IPluginLoader
{
public:
    virtual ~IPluginLoader() = default;
    // Peut compléter la référence (chemin local, version). Renvoie nullptr et une explication en cas d'échec.
    virtual std::shared_ptr<IRackEffect> loadPlugin (SlotState& slot, std::string& error) = 0;
};

class ConsoleController
{
public:
    ConsoleController (IAudioRouterBackend&, IPluginLoader&);
    ~ConsoleController();

    void start() { router.start (audio); }
    void stop() { router.stop(); }

    // --- État -------------------------------------------------------------------------------
    const ConsoleState& state() const noexcept { return current; }

    // Seule façon de modifier un réglage hors racks. Le changement est appliqué au moteur audio et
    // au moteur de routage.
    template <typename Change> void edit (Change&& change)
    {
        change (current);
        current.sanitise();
        apply();
    }

    void loadScene (ConsoleState scene, bool isSessionRestore = false);
    ConsoleState captureScene(); // état courant, avec celui des plugins

    // Nouvel essai pour les seuls plugins qui n'ont pas pu être chargés, par exemple parce que la scène
    // a été ouverte avant la fin de l'analyse. Les effets en service ne sont ni coupés ni recréés.
    void loadMissingPlugins();

    // --- Urgence ----------------------------------------------------------------------------
    // Coupe les huit bus d'un geste : plus rien ne sort. Rend ensuite à chacun son réglage d'avant ; une
    // scène enregistrée entre-temps garde ces réglages-là.
    void setPanic (bool);
    bool isPanic() const noexcept { return mutesBefore.has_value(); }

    // À appeler environ 30 fois par seconde. Renvoie true si l'état a changé hors de l'UI.
    bool pump();

    // --- Racks ------------------------------------------------------------------------------
    struct SlotView
    {
        std::uint64_t id = 0;          // stable tant que le slot existe
        std::string name, problem;     // problem : plugin introuvable, NaN, surcharge...
        float cpuLoad = 0.0f;
        int latencySamples = 0;
        IRackEffect* effect = nullptr; // nul si le plugin n'a pas pu être chargé
    };

    const RackState& rackState (RackId) const;
    std::vector<SlotView> slots (RackId) const;
    const Rack& liveRack (RackId id) const { return const_cast<ConsoleController*> (this)->audioRack (id); }

    void addSlot (RackId, SlotState);
    void removeSlot (RackId, size_t position);
    void moveSlot (RackId, size_t from, size_t to);
    // Change un effet de rack en le gardant ouvert : ni rechargement, ni perte de réglages.
    void transferSlot (RackId from, size_t position, RackId to, size_t target);
    void copySlot (RackId from, size_t position, RackId to, size_t target);
    void setRackBypass (RackId, bool);
    void setSlotBypass (RackId, size_t position, bool);
    void setSlotWet (RackId, size_t position, float);
    void setSlotParallel (RackId, size_t position, bool);
    void setSlotProgram (RackId, size_t position, int program, float parameter);

    // Appelé juste avant la destruction d'un effet : l'hôte ferme alors sa fenêtre.
    std::function<void (IRackEffect&)> onEffectAboutToClose;

    // --- Section FX de la console -----------------------------------------------------------
    // Position, dans le bus FX 1, de l'effet interne piloté par le sélecteur 1-16. Vide s'il a été retiré.
    std::optional<size_t> consoleEffectSlot() const;

    // --- Mesures ----------------------------------------------------------------------------
    ConsoleEngine& engine() noexcept { return audio; }
    IAudioRouterBackend& backend() noexcept { return router; }
    const RouterLevels& levels() const noexcept { return lastLevels; }
    const RouterStatus& status() const noexcept { return lastStatus; }

    // Pourquoi un lecteur (platine, studio) envoyé dans cette voie ne s'entend pas dans les enceintes, en une
    // phrase courte. Vide si tout va bien.
    std::string silenceReason (int destination) const;

    // Temps que met un son, au moins, de la console à sa sortie principale, en millisecondes : délai ajouté
    // par le moteur, un bloc, et les effets. La carte son et un casque sans fil s'y ajoutent, sans qu'on le sache.
    struct OutputDelay
    {
        double addedMs = 0.0, blockMs = 0.0, effectsMs = 0.0;
        double totalMs() const noexcept { return addedMs + blockMs + effectsMs; }
    };
    OutputDelay outputDelay() const;

    // Temps que met votre voix, au moins, du micro à la sortie A1..A5 où vous vous écoutez : un tampon pour le
    // micro, un pour la sortie, le délai ajouté exprès et les effets.
    struct VoiceDelay
    {
        double addedMs = 0.0, micMs = 0.0, outputMs = 0.0, effectsMs = 0.0;
        double totalMs() const noexcept { return addedMs + micMs + outputMs + effectsMs; }
    };
    VoiceDelay voiceDelay (int bus) const;
    // Tout ce qui raccourcit ce retour : aucun délai, tampons et entrées WDM au plus court, WDM au lieu de MME.
    void minimiseDelay();

    // Correction du casque ou des enceintes, par sortie A1..A5. Propre à la machine, comme les périphériques :
    // changer de scène n'y touche pas.
    const EqSettings& outputEq (int bus) const { return eqs[(size_t) bus]; }
    void setOutputEq (int bus, EqSettings);

private:
    struct LiveSlot
    {
        std::uint64_t id = 0;
        std::shared_ptr<RackSlot> slot; // nul si le chargement a échoué
        std::shared_ptr<IRackEffect> effect;
        std::string error;
    };
    using LiveRack = std::vector<LiveSlot>;

    RackState& editableRack (RackId);
    LiveRack& live (RackId);
    Rack& audioRack (RackId);
    LiveSlot instantiate (SlotState&);
    void rebuildRack (RackId);
    void publishRack (RackId);
    void retire (LiveSlot&);
    void apply();
    void pushToRouter();
    bool pullFromRouter (bool everything);

    IAudioRouterBackend& router;
    IPluginLoader& loader;
    ConsoleState current = ConsoleState::makeDefault();
    ConsoleEngine::OutputEqs eqs {};
    std::optional<std::array<bool, kNumBuses>> mutesBefore; // présents pendant l'urgence seulement

    std::array<LiveRack, spec::kNumChannels> preSlots, postSlots;
    std::array<LiveRack, kNumFxBuses> fxSlots;
    LiveRack usbSlots, masterSlots;
    std::uint64_t nextSlotId = 1;

    ConsoleEngine audio; // détruit avant les slots ci-dessus

    RouterParams lastRouter;
    RouterLevels lastLevels;
    RouterStatus lastStatus;
    std::uint32_t seenConnections = 0;
    bool pushOnConnect = false;
};
} // namespace c1202
