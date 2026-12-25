#include "ConsoleController.h"

#include <algorithm>
#include <utility>

namespace c1202
{
namespace
{
// Un plugin qui dépasse 90 % de la durée du bloc pendant une seconde est mis en bypass : au-delà,
// c'est toute la console qui craque.
constexpr float kSlotCpuLimit = 0.9f;

// Appelle visit (strip, faderDb, mute, solo, routes) pour chaque commande reliée à un strip.
template <typename State, typename Visitor>
void forEachMappedStrip (State& state, Visitor&& visit)
{
    for (auto& c : state.channels)
        if (c.strip != kUnassigned)
            visit ((size_t) c.strip, c.faderDb, c.mute, &c.solo, c.routes);
    if (state.usbReturn.strip != kUnassigned)
        visit ((size_t) state.usbReturn.strip, state.usbReturn.gainDb, state.usbReturn.mute, decltype (&state.channels[0].solo) { nullptr }, state.usbReturn.routes);
}
} // namespace

std::vector<RackId> allRacks()
{
    std::vector<RackId> ids;
    for (int c = 0; c < spec::kNumChannels; ++c)
        for (const auto kind : { RackId::Kind::channelPre, RackId::Kind::channelPost })
            ids.push_back ({ kind, c });
    ids.push_back ({ RackId::Kind::usbReturn, 0 });
    for (int f = 0; f < kNumFxBuses; ++f)
        ids.push_back ({ RackId::Kind::fx, f });
    ids.push_back ({ RackId::Kind::master, 0 });
    return ids;
}

ConsoleController::ConsoleController (IAudioRouterBackend& b, IPluginLoader& l) : router (b), loader (l)
{
    lastRouter = router.params();
    for (const auto id : allRacks())
        rebuildRack (id);
    apply();
}

ConsoleController::~ConsoleController()
{
    router.stop();
    for (const auto id : allRacks())
        for (auto& s : live (id))
            retire (s);
}

// --- Synchronisation avec le moteur de routage ----------------------------------------------
void ConsoleController::apply()
{
    audio.setState (current);
    // Si le moteur fait foi et n'est pas joignable, inutile d'accumuler des écritures.
    if (router.capabilities().consoleOwnsMix || lastStatus.isConnected())
        pushToRouter();
}

void ConsoleController::pushToRouter()
{
    // On n'envoie que les différences : l'API de Voicemeeter n'aime pas les rafales, et un strip
    // non relié à la console ne doit jamais être modifié.
    forEachMappedStrip (current, [this] (size_t strip, float db, bool mute, const bool* solo, const RouteMask& routes)
    {
        auto& last  = lastRouter.strips[strip];
        const int s = (int) strip;
        if (last.gainDb != db)
            router.setStripGain (s, last.gainDb = db);
        if (last.mute != mute)
            router.setStripMute (s, last.mute = mute);
        if (solo != nullptr && last.solo != *solo)
            router.setStripSolo (s, last.solo = *solo);
        for (size_t b = 0; b < routes.size(); ++b)
            if (last.routes[b] != routes[b])
                router.setRoute (s, (int) b, last.routes[b] = routes[b]);
    });
    for (size_t b = 0; b < current.buses.size(); ++b)
    {
        auto& last = lastRouter.buses[b];
        if (last.gainDb != current.buses[b].gainDb)
            router.setBusGain ((int) b, last.gainDb = current.buses[b].gainDb);
        if (last.mute != current.buses[b].mute)
            router.setBusMute ((int) b, last.mute = current.buses[b].mute);
    }
}

bool ConsoleController::pullFromRouter (bool everything)
{
    // Ce que le moteur n'a pas reste réglé par la console : ses valeurs n'y voudraient rien dire.
    const auto now     = router.params();
    const auto& layout = lastStatus.layout;
    bool changed = false;
    const auto take = [&] (auto& mine, const auto& last, const auto& theirs)
    {
        if ((everything || ! (theirs == last)) && ! (mine == theirs))
        {
            mine = theirs;
            changed = true;
        }
    };
    forEachMappedStrip (current, [&] (size_t strip, float& db, bool& mute, bool* solo, RouteMask& routes)
    {
        if (! layout.strips[strip])
            return;
        const auto& last   = lastRouter.strips[strip];
        const auto& theirs = now.strips[strip];
        take (db, last.gainDb, theirs.gainDb);
        take (mute, last.mute, theirs.mute);
        if (solo != nullptr)
            take (*solo, last.solo, theirs.solo);
        for (size_t b = 0; b < routes.size(); ++b)
            if (layout.buses[b])
                take (routes[b], last.routes[b], theirs.routes[b]);
    });
    for (size_t b = 0; b < current.buses.size(); ++b)
    {
        if (! layout.buses[b])
            continue;
        take (current.buses[b].gainDb, lastRouter.buses[b].gainDb, now.buses[b].gainDb);
        take (current.buses[b].mute, lastRouter.buses[b].mute, now.buses[b].mute);
    }
    lastRouter = now;
    if (changed)
        audio.setState (current);
    return changed;
}

bool ConsoleController::pump()
{
    audio.service();
    lastStatus = router.status();
    lastLevels = router.readLevels();
    if (! lastStatus.isConnected())
        return false;

    const auto connection = router.connectionCount();
    if (connection == seenConnections)
        return pullFromRouter (false);

    // Nouvelle connexion : soit la console impose ses réglages, soit elle adopte ceux du moteur, et ne lui
    // confie alors que les voies et les bus qu'il n'a pas.
    seenConnections = connection;
    lastStatus = router.status(); // l'édition a pu changer depuis la ligne d'avant
    if (! router.capabilities().consoleOwnsMix && ! pushOnConnect)
    {
        const bool changed = pullFromRouter (true);
        pushToRouter();
        return changed;
    }
    pushOnConnect = false;
    lastRouter = router.params();
    pushToRouter();
    return false;
}

void ConsoleController::loadScene (ConsoleState scene, bool isSessionRestore)
{
    // Une coupure d'urgence survit au changement de scène : rien ne doit repartir tout seul.
    const bool panic = isPanic();
    mutesBefore.reset();
    scene.sanitise();
    current = std::move (scene);
    for (const auto id : allRacks())
        rebuildRack (id);

    // Une scène ouverte hors connexion doit s'appliquer dès que le moteur répond. La reprise
    // automatique de session, elle, laisse les réglages de Voicemeeter tranquilles.
    if (! isSessionRestore && ! lastStatus.isConnected())
        pushOnConnect = true;
    if (panic)
        setPanic (true);
    apply();
}

void ConsoleController::setPanic (bool on)
{
    if (on == isPanic())
        return;
    if (on)
        mutesBefore.emplace();
    for (size_t b = 0; b < current.buses.size(); ++b)
    {
        auto& mute = current.buses[b].mute;
        if (on)
            (*mutesBefore)[b] = std::exchange (mute, true);
        else
            mute = mute && (*mutesBefore)[b]; // un bus rouvert à la main entre-temps le reste
    }
    if (! on)
        mutesBefore.reset();
    apply();
}

std::string ConsoleController::silenceReason (int destination) const
{
    const bool usb     = destination == kUsbDestination;
    const auto& ch     = current.channels[(size_t) (usb ? 0 : destination)];
    const auto& back   = current.usbReturn;
    const auto& routes = usb ? back.routes : ch.routes;
    if (isPanic())
        return "COUPER TOUT est actif";
    if ((usb ? back.strip : ch.strip) == kUnassigned)
        return "cette voie n'a pas d'entrée";
    if (usb ? back.mute : ch.mute)
        return "la voie est coupée (MUTE)";
    if ((usb ? back.gainDb : ch.faderDb) <= kFaderMinDb)
        return "le fader de la voie est en bas";
    if ((usb || ! ch.solo) && std::any_of (current.channels.begin(), current.channels.end(), [] (const ChannelState& c) { return c.solo && c.strip != kUnassigned; }))
        return "une autre voie est en solo";

    std::string closed; // une sortie allumée sur la voie, mais elle-même coupée
    for (size_t b = 0; b < (size_t) kNumHardwareBuses; ++b)
    {
        if (! routes[b] || ! lastStatus.layout.buses[b])
            continue;
        if (! current.buses[b].mute && current.buses[b].gainDb > kFaderMinDb)
            return {};
        closed = kBusNames[b];
    }
    return closed.empty() ? "la voie n'est envoyée vers aucune sortie A : allumez A1" : "la sortie " + closed + " est coupée";
}

ConsoleController::OutputDelay ConsoleController::outputDelay() const
{
    OutputDelay d;
    if (const auto timing = router.timing(); timing && current.master.mainBus != kUnassigned)
        d.addedMs = timing->busDelayMs (current.master.mainBus);
    d.blockMs = blockMs (lastStatus);
    if (lastStatus.sampleRate > 0.0)
        d.effectsMs = 1000.0 * audio.latency().total() / lastStatus.sampleRate;
    return d;
}

ConsoleController::VoiceDelay ConsoleController::voiceDelay (int bus) const
{
    VoiceDelay d;
    const auto timing = router.timing();
    const auto used   = router.devicesInUse();
    const double rate = lastStatus.sampleRate, block = blockMs (lastStatus);
    // Chaque carte travaille au rythme du tampon de son pilote ; à défaut de le connaître, à celui du moteur.
    const auto bufferMs = [&] (const DevicePath& path)
    {
        const int samples = timing && path.driver ? timing->buffers[(size_t) *path.driver] : 0;
        return samples > 0 && rate > 0.0 ? 1000.0 * samples / rate : block;
    };
    d.micMs = block;
    bool found = false;
    for (const auto& path : used.inputs) // le micro le plus lent
        if (! path.name.empty())
        {
            double ms = bufferMs (path);
            if (timing && path.driver == AudioDriver::wdm) // partagé, Windows livre le son par paquets de 10 ms
                ms = timing->hasShortestInput() ? std::min (ms, 1000.0 * EngineTiming::kMinBuffer / std::max (1.0, rate)) : std::max (ms, 10.0);
            d.micMs = std::exchange (found, true) ? std::max (d.micMs, ms) : ms;
        }
    d.outputMs = bus == A1 || bus >= kNumHardwareBuses ? block : bufferMs (used.outputs[(size_t) bus]); // A1 donne le rythme
    if (timing)
        d.addedMs = timing->busDelayMs (bus);
    if (rate > 0.0)
    {
        const auto l = audio.latency();
        d.effectsMs  = 1000.0 * (l.strips + l.fx + (bus == current.master.mainBus ? l.masterInsert : 0)) / rate;
    }
    return d;
}

void ConsoleController::minimiseDelay()
{
    if (auto t = router.timing())
    {
        t->removeDelays();
        t->setBuffers (EngineTiming::kMinBuffer);
        t->swiftInput = true;
        router.setTiming (*t);
    }
    const auto used = router.devicesInUse();
    for (size_t i = 0; i < used.inputs.size(); ++i)
        if (used.inputs[i].canLeaveMme())
            router.selectDriver (true, (int) i, AudioDriver::wdm);
    for (size_t b = 0; b < used.outputs.size(); ++b)
        if (used.outputs[b].canLeaveMme())
            router.selectDriver (false, (int) b, AudioDriver::wdm);
}

void ConsoleController::setOutputEq (int bus, EqSettings eq)
{
    eq.sanitise();
    eqs[(size_t) bus] = eq;
    audio.setOutputEqs (eqs);
}

ConsoleState ConsoleController::captureScene()
{
    for (const auto id : allRacks())
    {
        auto& slots = editableRack (id).slots;
        const auto& instances = live (id);
        for (size_t i = 0; i < slots.size(); ++i)
            // Un plugin absent de cette machine garde l'état lu dans la scène d'origine.
            if (slots[i].kind == SlotState::Kind::plugin && instances[i].effect != nullptr)
                slots[i].pluginState = instances[i].effect->saveState();
    }
    auto scene = current;
    if (mutesBefore)
        for (size_t b = 0; b < scene.buses.size(); ++b)
            scene.buses[b].mute = scene.buses[b].mute && (*mutesBefore)[b];
    return scene;
}

void ConsoleController::loadMissingPlugins()
{
    for (const auto id : allRacks())
    {
        auto& states    = editableRack (id).slots;
        auto& instances = live (id);
        bool loaded = false;
        for (size_t i = 0; i < instances.size(); ++i)
        {
            if (instances[i].effect != nullptr)
                continue;
            auto instance = instantiate (states[i]);
            instance.id   = instances[i].id; // c'est toujours le même slot
            loaded        = loaded || instance.effect != nullptr;
            instances[i]  = std::move (instance);
        }
        if (loaded)
            publishRack (id);
    }
}

// --- Racks ----------------------------------------------------------------------------------
RackState& ConsoleController::editableRack (RackId id)
{
    const auto i = (size_t) id.index;
    switch (id.kind)
    {
        case RackId::Kind::channelPre:  return current.channels[i].preFaderInsert;
        case RackId::Kind::channelPost: return current.channels[i].postFaderInsert;
        case RackId::Kind::usbReturn:   return current.usbReturn.insert;
        case RackId::Kind::fx:          return current.fx[i].rack;
        case RackId::Kind::master:      break;
    }
    return current.master.insert;
}

const RackState& ConsoleController::rackState (RackId id) const { return const_cast<ConsoleController*> (this)->editableRack (id); }

ConsoleController::LiveRack& ConsoleController::live (RackId id)
{
    const auto i = (size_t) id.index;
    switch (id.kind)
    {
        case RackId::Kind::channelPre:  return preSlots[i];
        case RackId::Kind::channelPost: return postSlots[i];
        case RackId::Kind::usbReturn:   return usbSlots;
        case RackId::Kind::fx:          return fxSlots[i];
        case RackId::Kind::master:      break;
    }
    return masterSlots;
}

Rack& ConsoleController::audioRack (RackId id)
{
    switch (id.kind)
    {
        case RackId::Kind::channelPre:  return audio.channelRack (id.index, ConsoleEngine::InsertPoint::preFader);
        case RackId::Kind::channelPost: return audio.channelRack (id.index, ConsoleEngine::InsertPoint::postFader);
        case RackId::Kind::usbReturn:   return audio.usbReturnRack();
        case RackId::Kind::fx:          return audio.fxRack (id.index);
        case RackId::Kind::master:      break;
    }
    return audio.masterRack();
}

ConsoleController::LiveSlot ConsoleController::instantiate (SlotState& s)
{
    LiveSlot instance;
    instance.id = nextSlotId++;
    if (s.kind == SlotState::Kind::plugin)
    {
        instance.effect = loader.loadPlugin (s, instance.error);
        if (instance.effect == nullptr)
            return instance;
    }
    else
    {
        auto fx = std::make_shared<MultiFx>();
        fx->setProgram (s.program);
        fx->setParameter (s.parameter);
        instance.effect = std::move (fx);
    }
    instance.slot = std::make_shared<RackSlot> (instance.effect);
    instance.slot->setBypass (s.bypass);
    instance.slot->setWet (s.wet);
    instance.slot->setCpuLimit (kSlotCpuLimit);
    return instance;
}

void ConsoleController::retire (LiveSlot& s)
{
    if (s.effect != nullptr && onEffectAboutToClose)
        onEffectAboutToClose (*s.effect);
}

void ConsoleController::rebuildRack (RackId id)
{
    auto& instances = live (id);
    for (auto& s : instances)
        retire (s);
    instances.clear();
    for (auto& s : editableRack (id).slots)
        instances.push_back (instantiate (s));
    publishRack (id);
}

void ConsoleController::publishRack (RackId id)
{
    std::vector<Rack::Entry> entries;
    const auto& states    = rackState (id).slots;
    const auto& instances = live (id);
    for (size_t i = 0; i < instances.size(); ++i)
        if (instances[i].slot != nullptr)
            entries.push_back ({ instances[i].slot, states[i].parallel });
    audioRack (id).setEntries (std::move (entries));
}

std::vector<ConsoleController::SlotView> ConsoleController::slots (RackId id) const
{
    std::vector<SlotView> views;
    const auto& states    = rackState (id).slots;
    const auto& instances = const_cast<ConsoleController*> (this)->live (id);
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const auto& s = instances[i];
        SlotView v;
        v.id     = s.id;
        v.effect = s.effect.get();
        if (s.slot == nullptr)
        {
            v.name    = states[i].plugin.name;
            v.problem = s.error;
        }
        else
        {
            v.name           = s.effect->name();
            v.cpuLoad        = s.slot->cpuLoad();
            v.latencySamples = s.slot->latencySamples();
            if (s.slot->fault() == SlotFault::invalidOutput)
                v.problem = "Signal invalide produit par le plugin : slot coupé. Cliquez sur ON pour réessayer.";
            else if (s.slot->fault() == SlotFault::cpuOverload)
                v.problem = "Trop gourmand pour la taille de bloc : slot coupé. Cliquez sur ON pour réessayer.";
        }
        views.push_back (std::move (v));
    }
    return views;
}

void ConsoleController::addSlot (RackId id, SlotState s)
{
    live (id).push_back (instantiate (s));
    editableRack (id).slots.push_back (std::move (s));
    publishRack (id);
    apply();
}

void ConsoleController::removeSlot (RackId id, size_t position)
{
    auto& states    = editableRack (id).slots;
    auto& instances = live (id);
    if (position >= states.size())
        return;
    retire (instances[position]);
    states.erase (states.begin() + (std::ptrdiff_t) position);
    instances.erase (instances.begin() + (std::ptrdiff_t) position);
    publishRack (id);
    apply();
}

void ConsoleController::moveSlot (RackId id, size_t from, size_t to)
{
    auto& states    = editableRack (id).slots;
    auto& instances = live (id);
    if (from >= states.size() || to >= states.size() || from == to)
        return;
    const auto shift = [from, to] (auto& v)
    {
        auto item = std::move (v[from]);
        v.erase (v.begin() + (std::ptrdiff_t) from);
        v.insert (v.begin() + (std::ptrdiff_t) to, std::move (item));
    };
    shift (states);
    shift (instances);
    publishRack (id);
}

void ConsoleController::transferSlot (RackId from, size_t position, RackId to, size_t target)
{
    auto& states    = editableRack (from).slots;
    auto& instances = live (from);
    if (position >= states.size())
        return;
    if (from == to)
        return moveSlot (from, position, std::min (target, states.size() - 1));

    auto state    = std::move (states[position]);
    auto instance = std::move (instances[position]);
    states.erase (states.begin() + (std::ptrdiff_t) position);
    instances.erase (instances.begin() + (std::ptrdiff_t) position);
    publishRack (from); // d'abord retiré, pour ne pas traiter deux signaux à la fois

    auto& newStates    = editableRack (to).slots;
    auto& newInstances = live (to);
    const auto at = (std::ptrdiff_t) std::min (target, newStates.size());
    state.parallel = false;
    newStates.insert (newStates.begin() + at, std::move (state));
    newInstances.insert (newInstances.begin() + at, std::move (instance));
    publishRack (to);
    apply();
}

void ConsoleController::copySlot (RackId from, size_t position, RackId to, size_t target)
{
    if (position >= rackState (from).slots.size())
        return;
    auto state = rackState (from).slots[position];
    if (const auto& effect = live (from)[position].effect; effect != nullptr && state.kind == SlotState::Kind::plugin)
        state.pluginState = effect->saveState();
    state.parallel = false;
    const auto last = rackState (to).slots.size();
    addSlot (to, std::move (state));
    moveSlot (to, last, std::min (target, last));
}

void ConsoleController::setRackBypass (RackId id, bool bypass)
{
    editableRack (id).bypass = bypass;
    apply();
}

void ConsoleController::setSlotBypass (RackId id, size_t position, bool bypass)
{
    editableRack (id).slots.at (position).bypass = bypass;
    if (auto& s = live (id).at (position).slot)
        s->setBypass (bypass);
    apply(); // le retour d'un bus FX dépend de la présence d'un slot actif
}

void ConsoleController::setSlotWet (RackId id, size_t position, float wet)
{
    editableRack (id).slots.at (position).wet = std::clamp (wet, 0.0f, 1.0f);
    if (auto& s = live (id).at (position).slot)
        s->setWet (wet);
}

void ConsoleController::setSlotParallel (RackId id, size_t position, bool parallel)
{
    editableRack (id).slots.at (position).parallel = parallel;
    publishRack (id);
}

void ConsoleController::setSlotProgram (RackId id, size_t position, int program, float parameter)
{
    auto& s = editableRack (id).slots.at (position);
    s.program   = std::clamp (program, 0, spec::kNumPrograms - 1);
    s.parameter = std::clamp (parameter, 0.0f, 1.0f);
    if (auto* fx = dynamic_cast<MultiFx*> (live (id).at (position).effect.get()))
    {
        fx->setProgram (s.program);
        fx->setParameter (s.parameter);
    }
}

std::optional<size_t> ConsoleController::consoleEffectSlot() const
{
    const auto& slots = current.fx[0].rack.slots;
    for (size_t i = 0; i < slots.size(); ++i)
        if (slots[i].kind == SlotState::Kind::builtInFx)
            return i;
    return std::nullopt;
}
} // namespace c1202
