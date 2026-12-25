#include "VoicemeeterBackend.h"

#include "core/util/ScopedNoDenormals.h"
#include "core/util/Utf16.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace c1202
{
namespace
{
using namespace std::chrono_literals;

constexpr auto kPollPeriod      = 20ms;  // cadence conseillée par l'API pour IsParametersDirty
constexpr auto kRetryPeriod     = 2s;
constexpr auto kWriteHoldOff    = 250ms; // délai pendant lequel l'API peut relire l'ancienne valeur
constexpr auto kAudioTimeout    = 1500ms;
constexpr auto kTimingPeriod    = 500ms; // les délais et tampons changent rarement
constexpr auto kRestartDelay    = 200ms; // regroupe plusieurs réglages en une seule relance du moteur
constexpr auto kDeviceHoldOff   = 1500ms; // le temps que Voicemeeter ouvre une autre carte et annonce son nom
constexpr size_t kMmeNameLength = 31;    // Windows coupe là les noms des périphériques MME
constexpr const char* kEngine   = "Voicemeeter";
constexpr const char* kLicenseNotice =
    "La licence est gérée par Voicemeeter (donationware). Son API ne communique pas l'état d'activation : "
    "ouvrez Voicemeeter pour le consulter ou enregistrer votre licence.";

constexpr std::array<const char*, kDriverNames.size()> kDriverIds { "mme", "wdm", "ks", "asio" }; // dans l'API

// Ici, s et b sont des numéros de l'API, propres à l'édition.
std::string stripName (int s, const char* p) { return "Strip[" + std::to_string (s) + "]." + p; }
std::string busName (int b, const char* p) { return "Bus[" + std::to_string (b) + "]." + p; }
std::string delayName (int b) { return "Option.delay[" + std::to_string (b) + "]"; }
std::string eqDelayName (int b, int channel) { return busName (b, "EQ.channel[") + std::to_string (channel) + "].Delay"; }
std::string bufferName (size_t driver) { return std::string ("Option.buffer.") + kDriverIds[driver]; }
constexpr const char* kExclusiveName = "Option.mode.exclusif";
constexpr const char* kSwiftName     = "Option.mode.swift";

// L'API prend des char* non const mais ne les modifie pas.
char* arg (const std::string& s) { return const_cast<char*> (s.c_str()); }

template <std::size_t size>
std::string fromApi (char16_t (&text)[size])
{
    text[size - 1] = 0;
    return utf16ToUtf8 (text);
}

std::string readString (const vmr::Functions& api, const std::string& name)
{
    char16_t text[512] {};
    return api.getParameterStringW (arg (name), text) == 0 ? fromApi (text) : std::string();
}

float readFloat (const vmr::Functions& api, const std::string& name, float fallback)
{
    float value = 0.0f;
    return api.getParameterFloat (arg (name), &value) == 0 ? value : fallback;
}

std::string deviceId (size_t driver, const std::string& name) { return std::string (kDriverIds[driver]) + ":" + name; }

// Un même périphérique porte le même nom par WDM et par MME, sauf que MME le coupe.
bool sameCard (const std::string& a, const std::string& b)
{
    const auto cutFrom = [] (const std::string& cut, const std::string& whole) { return whole.starts_with (cut) && utf8ToUtf16 (cut).size() == kMmeNameLength; };
    return a == b || cutFrom (a, b) || cutFrom (b, a);
}

std::string milliseconds (double ms)
{
    const auto tenths = std::lround (ms * 10.0);
    return std::to_string (tenths / 10) + (tenths % 10 != 0 ? "." + std::to_string (tenths % 10) : "") + " ms";
}
} // namespace

VoicemeeterBackend::VoicemeeterBackend (LibraryLoader loader) : load (std::move (loader))
{
    // Dans l'ordre de indexOf() et indexOfBus(). Les noms viennent à la connexion, avec l'édition.
    const auto toggle = [] (bool v) { return v ? 1.0f : 0.0f; };
    const auto add    = [this] (auto get, auto set, float tolerance) { bindings.push_back ({ {}, std::move (get), std::move (set), tolerance }); };
    for (size_t i = 0; i < (size_t) kNumStrips; ++i)
    {
        add ([i] (const RouterParams& p) { return p.strips[i].gainDb; },
             [i] (RouterParams& p, float v) { p.strips[i].gainDb = std::clamp (v, kFaderMinDb, kFaderMaxDb); }, 0.05f);
        add ([=] (const RouterParams& p) { return toggle (p.strips[i].mute); }, [i] (RouterParams& p, float v) { p.strips[i].mute = v > 0.5f; }, 0.5f);
        add ([=] (const RouterParams& p) { return toggle (p.strips[i].solo); }, [i] (RouterParams& p, float v) { p.strips[i].solo = v > 0.5f; }, 0.5f);
        for (size_t b = 0; b < (size_t) kNumBuses; ++b)
            add ([=] (const RouterParams& p) { return toggle (p.strips[i].routes[b]); }, [=] (RouterParams& p, float v) { p.strips[i].routes[b] = v > 0.5f; }, 0.5f);
    }
    for (size_t i = 0; i < (size_t) kNumBuses; ++i)
    {
        add ([i] (const RouterParams& p) { return p.buses[i].gainDb; },
             [i] (RouterParams& p, float v) { p.buses[i].gainDb = std::clamp (v, kFaderMinDb, kFaderMaxDb); }, 0.05f);
        add ([=] (const RouterParams& p) { return toggle (p.buses[i].mute); }, [i] (RouterParams& p, float v) { p.buses[i].mute = v > 0.5f; }, 0.5f);
    }
    setStatus (RouterState::stopped, {});
}

VoicemeeterBackend::~VoicemeeterBackend() { stop(); }

void VoicemeeterBackend::start (IRouterAudioProcessor& p)
{
    stop();
    processor.store (&p);
    setStatus (RouterState::connecting, "Recherche de Voicemeeter...");
    thread = std::jthread ([this] (std::stop_token token) { run (token); });
}

void VoicemeeterBackend::stop()
{
    thread = {};
    processor.store (nullptr);
    setStatus (RouterState::stopped, {});
}

// --- Appelable depuis le thread de messages -------------------------------------------------
RouterStatus VoicemeeterBackend::status() const
{
    const std::scoped_lock lock (mutex);
    auto s = currentStatus;
    s.sampleRate = audioRate.load();
    s.blockSize  = audioBlock.load();
    return s;
}

RouterParams VoicemeeterBackend::params() const
{
    const std::scoped_lock lock (mutex);
    return known;
}

void VoicemeeterBackend::queueWrite (size_t binding, float value)
{
    const std::scoped_lock lock (mutex);
    bindings[binding].set (known, value); // visible tout de suite par params()
    pendingFloats[binding] = value;
}

void VoicemeeterBackend::setStripGain (int s, float db) { queueWrite (indexOf (s, stripGain), std::clamp (db, kFaderMinDb, kFaderMaxDb)); }
void VoicemeeterBackend::setStripMute (int s, bool v) { queueWrite (indexOf (s, stripMute), v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setStripSolo (int s, bool v) { queueWrite (indexOf (s, stripSolo), v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setRoute (int s, int b, bool v) { queueWrite (indexOf (s, stripRoute + (size_t) b), v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setBusGain (int b, float db) { queueWrite (indexOfBus (b, busGain), std::clamp (db, kFaderMinDb, kFaderMaxDb)); }
void VoicemeeterBackend::setBusMute (int b, bool v) { queueWrite (indexOfBus (b, busMute), v ? 1.0f : 0.0f); }

RouterLevels VoicemeeterBackend::readLevels()
{
    const std::scoped_lock lock (mutex);
    return std::exchange (levels, {});
}

std::vector<AudioDevice> VoicemeeterBackend::devices() const
{
    const std::scoped_lock lock (mutex);
    return deviceList;
}

DeviceAssignments VoicemeeterBackend::deviceAssignments() const
{
    const std::scoped_lock lock (mutex);
    return assigned;
}

void VoicemeeterBackend::setDeviceAssignments (const DeviceAssignments& wanted)
{
    const std::scoped_lock lock (mutex);
    const auto choose = [] (const auto& from, auto& to, auto& chosen)
    {
        for (size_t i = 0; i < to.size(); ++i)
            if (from[i] != to[i])
            {
                to[i]     = from[i];
                chosen[i] = true;
            }
    };
    choose (wanted.inputs, assigned.inputs, inputChosen);
    choose (wanted.outputs, assigned.outputs, outputChosen);
}

std::optional<EngineTiming> VoicemeeterBackend::timing() const
{
    const std::scoped_lock lock (mutex);
    return knownTiming;
}

void VoicemeeterBackend::setTiming (const EngineTiming& wanted)
{
    const std::scoped_lock lock (mutex);
    const auto* edition = layout.load();
    if (! knownTiming || edition == nullptr)
        return;
    auto& t = *knownTiming;
    const auto delay = [] (float ms) { return std::isfinite (ms) ? std::clamp (ms, 0.0f, EngineTiming::kMaxDelayMs) : 0.0f; };
    for (size_t b = 0; b < (size_t) kNumBuses; ++b)
    {
        if (! edition->hasBus (b))
            continue;
        if (b < t.delayMs.size() && t.delayMs[b] != delay (wanted.delayMs[b]))
            pendingOptions[delayName (edition->bus[b])] = t.delayMs[b] = delay (wanted.delayMs[b]);
        if (t.eqDelayMs[b] != delay (wanted.eqDelayMs[b]))
        {
            t.eqDelayMs[b] = delay (wanted.eqDelayMs[b]);
            for (int channel = 0; channel < VoicemeeterLayout::kBusWidth; ++channel)
                pendingOptions[eqDelayName (edition->bus[b], channel)] = t.eqDelayMs[b];
        }
    }
    for (size_t d = 0; d < t.buffers.size(); ++d)
    {
        const bool byDriver = d == (size_t) AudioDriver::asio && wanted.buffers[d] == 0;
        const int samples   = byDriver ? 0 : std::clamp (wanted.buffers[d], EngineTiming::kMinBuffer, EngineTiming::kMaxBuffer);
        if (wanted.buffers[d] != EngineTiming::kUnknownBuffer && t.buffers[d] != samples)
            pendingOptions[bufferName (d)] = (float) (t.buffers[d] = samples);
    }
    if (t.exclusiveInput != wanted.exclusiveInput)
        pendingOptions[kExclusiveName] = (t.exclusiveInput = wanted.exclusiveInput) ? 1.0f : 0.0f;
    if (t.swiftInput != wanted.swiftInput)
        pendingOptions[kSwiftName] = (t.swiftInput = wanted.swiftInput) ? 1.0f : 0.0f;
}

EngineDevices VoicemeeterBackend::devicesInUse() const
{
    const std::scoped_lock lock (mutex);
    return used;
}

void VoicemeeterBackend::selectDriver (bool isInput, int index, AudioDriver driver)
{
    const std::scoped_lock lock (mutex);
    const auto* edition = layout.load();
    const auto i        = (size_t) index;
    if (edition == nullptr || ! (isInput ? edition->hasStrip (i) : edition->hasBus (i)))
        return;
    auto& path    = isInput ? used.inputs[i] : used.outputs[i];
    const auto id = path.choice (driver);
    if (id.empty() || path.driver == driver)
        return;
    const auto name = id.substr (id.find (':') + 1);
    pendingDevices[(isInput ? stripName (edition->strip[i], "") : busName (edition->bus[i], "")) + "device." + kDriverIds[(size_t) driver]] = name;
    (isInput ? inputPicked[i] : outputPicked[i]) = id;
    // Un choix enregistré par la console serait réappliqué au prochain démarrage : il suit.
    if (auto& saved = isInput ? assigned.inputs[i] : assigned.outputs[i]; ! saved.empty())
        saved = id;
    path = findPath (isInput, i, name);
}

bool VoicemeeterBackend::repair (RepairAction action)
{
    const std::scoped_lock lock (mutex);
    switch (action)
    {
        case RepairAction::launchBanana:       launchRequested  = vmr::editionBanana; return true;
        case RepairAction::launchPotato:       launchRequested  = vmr::editionPotato; return true;
        case RepairAction::showEngine:         showRequested    = true; return true;
        case RepairAction::restartAudioEngine: restartRequested = true; return true;
        case RepairAction::launchEngine:
        case RepairAction::openTimingSettings:
        case RepairAction::openDownloadPage:
        case RepairAction::openSystemSoundSettings:
        case RepairAction::none:               break;
    }
    return false;
}

std::vector<DiagnosticItem> VoicemeeterBackend::diagnose()
{
    using enum DiagnosticItem::Severity;
    const auto system = vmr::runSystemChecks();
    const auto s = status();
    std::vector<DiagnosticItem> items;

    items.push_back (system.audioServiceRunning
        ? DiagnosticItem { ok, "Service Audio Windows", "Actif." }
        : DiagnosticItem { error, "Service Audio Windows", "Arrêté. Démarrez « Audio Windows » dans services.msc.", RepairAction::openSystemSoundSettings });

    if (s.state == RouterState::engineMissing)
    {
        items.push_back ({ error, kEngine, s.message + " Installez Voicemeeter Banana ou Potato, puis redémarrez Windows : ses périphériques "
                                                       "virtuels n'apparaissent qu'après redémarrage.", RepairAction::openDownloadPage });
        return items;
    }
    if (! s.isConnected()) // pas lancé, ou lancé en édition Standard
    {
        if (system.hasBanana)
            items.push_back ({ error, kBananaLayout.name, "Trois entrées et deux entrées virtuelles, sorties A1 à A3, B1 et B2.", RepairAction::launchBanana });
        if (system.hasPotato)
            items.push_back ({ error, kPotatoLayout.name, "Cinq entrées et trois entrées virtuelles, sorties A1 à A5, B1 à B3.", RepairAction::launchPotato });
        return items;
    }

    items.push_back ({ ok, s.engineName, "Connecté, version " + s.engineVersion + "." });

    const std::scoped_lock lock (mutex);
    const bool virtualDevices = std::any_of (deviceList.begin(), deviceList.end(), [] (const AudioDevice& d)
    {
        std::string lower = d.name;
        std::transform (lower.begin(), lower.end(), lower.begin(), [] (unsigned char c) { return (char) std::tolower (c); });
        return lower.find ("voicemeeter") != std::string::npos;
    });
    items.push_back (virtualDevices
        ? DiagnosticItem { ok, "Périphériques virtuels", "Présents dans Windows." }
        : DiagnosticItem { warning, "Périphériques virtuels", "Introuvables dans Windows. Redémarrez l'ordinateur après l'installation de Voicemeeter." });

    const auto& a1 = used.outputs[A1];
    items.push_back (a1.name.empty()
        ? DiagnosticItem { error, "Sortie A1", "Aucun périphérique choisi. A1 donne l'horloge : sans lui, Voicemeeter ne traite aucun son.", RepairAction::showEngine }
        : DiagnosticItem { ok, "Sortie A1", a1.name + (a1.driver ? std::string (", par ") + kDriverNames[(size_t) *a1.driver] : "") + "." });

    if (! audioProblem.empty())
        items.push_back ({ error, "Flux audio", audioProblem, RepairAction::restartAudioEngine });
    else if (s.state == RouterState::connectedNoAudio)
        items.push_back ({ warning, "Flux audio", "Aucun bloc audio reçu.", RepairAction::restartAudioEngine });
    else
        items.push_back ({ ok, "Flux audio", std::to_string ((int) s.sampleRate) + " Hz, blocs de " + std::to_string (s.blockSize)
                                             + " échantillons." });

    if (knownTiming)
    {
        std::string delays;
        for (int b = 0; b < kNumBuses; ++b)
            if (const float ms = knownTiming->busDelayMs (b); ms > 0.0f)
                delays += (delays.empty() ? "" : ", ") + std::string (kBusNames[(size_t) b]) + " " + milliseconds (ms);
        const double block = blockMs (s);
        const auto slow    = [] (const DevicePath& path) { return path.driver == AudioDriver::mme; };
        if (! delays.empty())
            items.push_back ({ warning, "Retard du son", "Voicemeeter retarde exprès ses sorties : " + delays + ". Remettez ces délais à zéro si vous vous entendez en retard.", RepairAction::openTimingSettings });
        else if (std::any_of (used.inputs.begin(), used.inputs.end(), slow) || std::any_of (used.outputs.begin(), used.outputs.end(), slow))
            items.push_back ({ warning, "Retard du son", "Un micro ou une sortie passe par MME, le pilote le plus lent. WDM ou KS réduisent le retour de votre voix.", RepairAction::openTimingSettings });
        else if (block > 25.0)
            items.push_back ({ warning, "Retard du son", "Aucun délai ajouté, mais le tampon est long : " + milliseconds (block) + ". Un tampon plus court réduit le retard.", RepairAction::openTimingSettings });
        else
            items.push_back ({ ok, "Retard du son", "Aucun délai ajouté ; tampon de " + milliseconds (block) + ". En cas de craquements, augmentez-le.", RepairAction::openTimingSettings });
    }
    items.push_back ({ info, "Licence", kLicenseNotice, RepairAction::showEngine });
    return items;
}

// --- Thread de scrutation -------------------------------------------------------------------
// L'API impose que IsParametersDirty et GetLevel soient toujours appelés du même thread.
void VoicemeeterBackend::setStatus (RouterState state, std::string message)
{
    const std::scoped_lock lock (mutex);
    currentStatus.state      = state;
    currentStatus.message    = std::move (message);
    if (currentStatus.engineName.empty())
        currentStatus.engineName = kEngine;
    currentStatus.licenseNotice = kLicenseNotice;
}

void VoicemeeterBackend::run (std::stop_token token)
{
    const auto sleep = [&token] (Clock::duration d)
    {
        for (const auto end = Clock::now() + d; ! token.stop_requested() && Clock::now() < end;)
            std::this_thread::sleep_for (std::min<Clock::duration> (d, 20ms));
    };

    // 1. Charger la DLL. L'utilisateur peut installer Voicemeeter pendant que l'application tourne.
    while (! token.stop_requested() && library == nullptr)
    {
        std::string error;
        library = load (error);
        if (library == nullptr)
        {
            setStatus (RouterState::engineMissing, error);
            sleep (kRetryPeriod);
        }
    }
    if (library == nullptr)
        return;
    api = &library->functions();

    // 2. Un seul Login pour toute la durée de vie, que Voicemeeter soit lancé ou non.
    while (! token.stop_requested() && api->login() < 0)
    {
        setStatus (RouterState::error, "Voicemeeter refuse la connexion (4 applications clientes au maximum).");
        sleep (kRetryPeriod);
    }

    // 3. Scrutation. Un code négatif signifie que Voicemeeter est fermé, positif qu'il est (re)venu.
    bool connected = false;
    while (! token.stop_requested())
    {
        vmr::Long edition = 0;
        bool show = false, restart = false;
        {
            const std::scoped_lock lock (mutex);
            edition = std::exchange (launchRequested, 0);
            show    = std::exchange (showRequested, false);
            restart = std::exchange (restartRequested, false);
        }
        if (edition != 0 && api->runVoicemeeter (edition + vmr::launch64) != 0 && api->runVoicemeeter (edition) != 0)
            setStatus (RouterState::engineNotRunning, std::string (VoicemeeterLayout::find (edition)->name) + " n'a pas pu être lancé.");

        const auto dirty = api->isParametersDirty();
        if (dirty < 0)
        {
            if (connected)
                disconnect (RouterState::engineNotRunning, "Voicemeeter a été fermé. Reconnexion automatique à son retour.");
            else if (status().state != RouterState::engineNotRunning)
                setStatus (RouterState::engineNotRunning, "Voicemeeter n'est pas lancé.");
            connected = false;
            sleep (250ms);
            continue;
        }

        if (! connected)
        {
            connected = connect();
            if (! connected)
            {
                sleep (500ms);
                continue;
            }
        }
        if (show)
            api->setParameterFloat (arg ("Command.Show"), 1.0f);
        if (restart || (restartAt && Clock::now() >= *restartAt))
        {
            api->setParameterFloat (arg ("Command.Restart"), 1.0f);
            restartAt.reset();
        }

        if (dirty > 0)
        {
            readParameters (false);
            readDevices();
        }
        flushWrites();
        updateRealtime();
        readDevicesInUse();
        readTiming();
        pollLevels();
        superviseAudio();
        std::this_thread::sleep_for (kPollPeriod);
    }

    if (callbackRegistered)
    {
        api->audioCallbackStop();
        api->audioCallbackUnregister();
        callbackRegistered = false;
    }
    flushWrites();
    api->logout();
    library.reset();
    api = nullptr;
}

bool VoicemeeterBackend::connect()
{
    vmr::Long type = 0, version = 0;
    if (api->getVoicemeeterType (&type) != 0)
        return false;
    const auto* edition = VoicemeeterLayout::find (type);
    if (edition == nullptr)
    {
        setStatus (RouterState::wrongEdition, "Voicemeeter Standard est lancé, mais il n'a que trois voies et deux bus. Fermez-le, puis lancez Banana ou Potato.");
        return false;
    }
    api->getVoicemeeterVersion (&version);
    layout.store (edition);
    {
        const std::scoped_lock lock (mutex);
        currentStatus.engineName = edition->name;
        currentStatus.layout     = edition->forRouter();
        const auto v = (std::uint32_t) version;
        currentStatus.engineVersion = std::to_string (v >> 24) + "." + std::to_string ((v >> 16) & 255) + "."
                                    + std::to_string ((v >> 8) & 255) + "." + std::to_string (v & 255);
    }
    nameBindings();
    readParameters (true);
    updateRealtime();
    readDevices();
    lastTimingRead = {};
    readDevicesInUse();
    readTiming();
    startAudio();
    setStatus (RouterState::connectedNoAudio, "Connecté, en attente du flux audio.");
    connections.fetch_add (1);
    return true;
}

void VoicemeeterBackend::nameBindings()
{
    const auto& edition = *layout.load();
    const std::scoped_lock lock (mutex);
    for (int s = 0; s < kNumStrips; ++s)
    {
        const int n = edition.strip[(size_t) s];
        const auto name = [&] (size_t param, const char* text, bool present = true) { bindings[indexOf (s, param)].name = present && edition.hasStrip ((size_t) s) ? stripName (n, text) : std::string(); };
        name (stripGain, "Gain");
        name (stripMute, "Mute");
        name (stripSolo, "Solo");
        for (size_t b = 0; b < (size_t) kNumBuses; ++b)
            name (stripRoute + b, kBusNames[b], edition.hasBus (b));
    }
    for (int b = 0; b < kNumBuses; ++b)
    {
        const bool present = edition.hasBus ((size_t) b);
        bindings[indexOfBus (b, busGain)].name = present ? busName (edition.bus[(size_t) b], "Gain") : std::string();
        bindings[indexOfBus (b, busMute)].name = present ? busName (edition.bus[(size_t) b], "Mute") : std::string();
    }
}

void VoicemeeterBackend::disconnect (RouterState state, std::string message)
{
    if (callbackRegistered)
        api->audioCallbackUnregister();
    callbackRegistered = false;
    audioRate.store (0);
    audioBlock.store (0);
    {
        const std::scoped_lock lock (mutex);
        levels = {};
        audioProblem.clear();
        pendingFloats.clear(); // à la reconnexion, Voicemeeter fait foi
        pendingOptions.clear();
        pendingDevices.clear();
        knownTiming.reset();
        used = {};
    }
    restartAt.reset();
    setStatus (state, std::move (message));
}

void VoicemeeterBackend::startAudio()
{
    char client[64] = "Console 1202";
    const auto mode = vmr::modeInputInsert | vmr::modeOutputInsert;
    const auto result = api->audioCallbackRegister (mode, &VoicemeeterBackend::audioCallback, this, client);
    callbackRegistered = result == 0;
    if (callbackRegistered)
        api->audioCallbackStart();

    client[63] = 0;
    for (auto& c : client) // le nom de l'autre application est dans la page de code locale
        if ((unsigned char) c >= 128)
            c = '?';
    lastAudioStart = lastAudioProgress = Clock::now();
    const std::scoped_lock lock (mutex);
    audioProblem = result == 0 ? std::string()
                 : result == 1 ? std::string ("Les points d'insertion de Voicemeeter sont déjà pris par « ") + client
                                     + " ». Fermez cette application : Voicemeeter n'en accepte qu'une à la fois."
                               : std::string ("Voicemeeter a refusé le flux audio.");
}

void VoicemeeterBackend::superviseAudio()
{
    const auto now = Clock::now();
    const auto blocks = audioBlocks.load();
    if (blocks != lastSeenBlocks)
    {
        lastSeenBlocks    = blocks;
        lastAudioProgress = now;
        if (status().state != RouterState::running)
            setStatus (RouterState::running, {});
    }
    else if (now - lastAudioProgress > kAudioTimeout && status().state == RouterState::running)
    {
        setStatus (RouterState::connectedNoAudio, "Voicemeeter ne fournit plus d'audio. Vérifiez la sortie A1.");
    }

    // Changement de périphérique ou de fréquence : l'API demande de relancer le flux.
    if (audioChanged.exchange (false) && callbackRegistered)
    {
        api->audioCallbackStart();
        lastAudioStart = now;
    }
    else if (now - lastAudioProgress > kAudioTimeout && now - lastAudioStart > kRetryPeriod)
    {
        lastAudioStart = now;
        if (callbackRegistered)
            api->audioCallbackStart();
        else
            startAudio();
    }
}

void VoicemeeterBackend::flushWrites()
{
    const auto* edition = layout.load();
    if (edition == nullptr)
        return;
    std::map<size_t, float> floats;
    std::map<std::string, float> options;
    std::map<std::string, std::string> strings;
    {
        const std::scoped_lock lock (mutex);
        floats.swap (pendingFloats);
        options.swap (pendingOptions);
        strings.swap (pendingDevices);
        if (! strings.empty())
            lastDeviceWrite = Clock::now();
        // Identifiant d'un périphérique : « api:nom », ex. « wdm:Haut-parleurs (Realtek) ». Un choix fait pour
        // une entrée que cette édition n'a pas attend son retour : chez Banana, Strip[3] est déjà VAIO.
        const auto assign = [&strings] (const std::string& prefix, const std::string& id)
        {
            if (const auto colon = id.find (':'); colon != std::string::npos)
                strings[prefix + "device." + id.substr (0, colon)] = id.substr (colon + 1);
            else if (id.empty())
                strings[prefix + "device.wdm"] = "";
        };
        for (size_t i = 0; i < inputChosen.size(); ++i)
            if (edition->hasStrip (i) && std::exchange (inputChosen[i], false))
                assign (stripName (edition->strip[i], ""), assigned.inputs[i]);
        for (size_t i = 0; i < outputChosen.size(); ++i)
            if (edition->hasBus (i) && std::exchange (outputChosen[i], false))
                assign (busName (edition->bus[i], ""), assigned.outputs[i]);
    }
    const auto now = Clock::now();
    for (const auto& [index, value] : floats)
        if (auto& b = bindings[index]; ! b.name.empty())
        {
            api->setParameterFloat (arg (b.name), value);
            b.lastWrite = now;
        }
    for (const auto& [name, value] : options)
    {
        api->setParameterFloat (arg (name), value);
        lastTimingWrite = now;
        if (name.starts_with ("Option.buffer") || name == kExclusiveName || name == kSwiftName)
            restartAt = now + kRestartDelay;
    }
    for (const auto& [name, value] : strings)
    {
        auto text = utf8ToUtf16 (value);
        api->setParameterStringW (arg (name), text.data());
    }
}

void VoicemeeterBackend::updateRealtime()
{
    const auto& edition = *layout.load();
    const std::scoped_lock lock (mutex);
    const auto audible = audibleStrips (known.strips);
    bool localSolo = false;
    for (size_t s = 0; s < known.strips.size(); ++s)
        localSolo = localSolo || (known.strips[s].solo && ! edition.hasStrip (s));
    for (size_t s = 0; s < known.strips.size(); ++s)
    {
        std::uint32_t routes = 0;
        for (size_t b = 0; b < (size_t) kNumBuses; ++b)
            routes |= known.strips[s].routes[b] ? 1u << b : 0u;
        rtFader[s].store (faderGain (known.strips[s].gainDb), std::memory_order_relaxed);
        rtAudible[s].store (audible[s], std::memory_order_relaxed);
        rtRoutes[s].store (routes, std::memory_order_relaxed);
        rtHushed[s].store (localSolo && ! known.strips[s].solo, std::memory_order_relaxed);
    }
}

void VoicemeeterBackend::readParameters (bool initial)
{
    const auto now = Clock::now();
    for (size_t i = 0; i < bindings.size(); ++i)
    {
        auto& b = bindings[i];
        if (b.name.empty())
            continue;
        // Juste après une écriture, l'API peut encore rendre l'ancienne valeur : la prendre pour un
        // changement fait dans Voicemeeter ferait sauter le fader que l'utilisateur est en train de bouger.
        if (! initial && now - b.lastWrite < kWriteHoldOff)
            continue;
        float value = 0.0f;
        if (api->getParameterFloat (arg (b.name), &value) != 0)
            continue;
        const std::scoped_lock lock (mutex);
        if (pendingFloats.contains (i))
            continue;
        if (initial || std::abs (b.get (known) - value) > b.tolerance)
            b.set (known, value);
    }
}

void VoicemeeterBackend::readTiming()
{
    const auto now = Clock::now();
    if (now - lastTimingRead < kTimingPeriod || now - lastTimingWrite < kWriteHoldOff)
        return;
    lastTimingRead = now;

    const auto& edition = *layout.load();
    EngineTiming t;
    for (size_t b = 0; b < (size_t) kNumBuses; ++b)
    {
        if (! edition.hasBus (b))
            continue;
        if (b < t.delayMs.size())
            t.delayMs[b] = readFloat (*api, delayName (edition.bus[b]), 0.0f);
        if (readFloat (*api, busName (edition.bus[b], "EQ.on"), 0.0f) > 0.5f)
            for (int channel = 0; channel < VoicemeeterLayout::kBusWidth; ++channel)
                t.eqDelayMs[b] = std::max (t.eqDelayMs[b], readFloat (*api, eqDelayName (edition.bus[b], channel), 0.0f));
    }
    for (size_t d = 0; d < t.buffers.size(); ++d)
        t.buffers[d] = (int) std::lround (readFloat (*api, bufferName (d), (float) EngineTiming::kUnknownBuffer));
    t.exclusiveInput = readFloat (*api, kExclusiveName, 0.0f) > 0.5f;
    t.swiftInput     = readFloat (*api, kSwiftName, 0.0f) > 0.5f;

    const std::scoped_lock lock (mutex);
    if (! pendingOptions.empty()) // réglé pendant la lecture : la prochaine en tiendra compte
        return;
    knownTiming = t;
}

void VoicemeeterBackend::readDevices()
{
    std::vector<AudioDevice> found;
    const auto enumerate = [&found] (bool input, vmr::Long count, auto describe)
    {
        for (vmr::Long i = 0; i < count; ++i)
        {
            vmr::Long type = 0;
            char16_t name[512] {}, hardware[512] {};
            if (describe (i, &type, name, hardware) != 0)
                continue;
            const char* kind = type == 1 ? "mme" : type == 3 ? "wdm" : type == 4 ? "ks" : type == 5 ? "asio" : nullptr;
            if (kind != nullptr)
            {
                const auto label = fromApi (name);
                found.push_back ({ std::string (kind) + ":" + label, label + " [" + kind + "]", input });
            }
        }
    };
    enumerate (true, api->inputGetDeviceNumber(), api->inputGetDeviceDescW);
    enumerate (false, api->outputGetDeviceNumber(), api->outputGetDeviceDescW);

    const std::scoped_lock lock (mutex);
    deviceList = std::move (found);
}

void VoicemeeterBackend::readDevicesInUse()
{
    // Au même rythme que les délais, qui sont lus juste après.
    const auto now = Clock::now();
    if (now - lastTimingRead < kTimingPeriod || now - lastDeviceWrite < kDeviceHoldOff)
        return;
    const auto& edition = *layout.load();
    std::array<std::string, kNumHardwareStrips> inputs;
    std::array<std::string, kNumHardwareBuses> outputs;
    for (size_t i = 0; i < inputs.size(); ++i)
        if (edition.hasStrip (i))
            inputs[i] = readString (*api, stripName (edition.strip[i], "device.name"));
    for (size_t b = 0; b < outputs.size(); ++b)
        if (edition.hasBus (b))
            outputs[b] = readString (*api, busName (edition.bus[b], "device.name"));

    const std::scoped_lock lock (mutex);
    if (! pendingDevices.empty()) // choisi pendant la lecture
        return;
    for (size_t i = 0; i < inputs.size(); ++i)
        used.inputs[i] = findPath (true, i, inputs[i]);
    for (size_t b = 0; b < outputs.size(); ++b)
        used.outputs[b] = findPath (false, b, outputs[b]);
}

// L'API donne le nom du périphérique en service, pas son pilote. On le déduit de la liste des périphériques ; si
// le nom existe sous plusieurs pilotes, de ce qui a été choisi ici ou, pour A1, de la taille des blocs. Sinon on
// ne prétend pas savoir.
DevicePath VoicemeeterBackend::findPath (bool isInput, size_t index, const std::string& name) const
{
    DevicePath path;
    path.name = name;
    if (name.empty())
        return path;

    std::vector<AudioDriver> candidates;
    for (size_t d = 0; d < path.choices.size(); ++d)
    {
        const auto exact = deviceId (d, name), prefix = deviceId (d, {});
        int similar = 0;
        for (const auto& device : deviceList)
        {
            if (device.isInput != isInput || ! device.id.starts_with (prefix))
                continue;
            if (device.id == exact)
            {
                candidates.push_back ((AudioDriver) d);
                path.choices[d] = exact;
                similar = 1;
                break;
            }
            if (sameCard (device.id.substr (prefix.size()), name))
            {
                path.choices[d] = device.id;
                ++similar;
            }
        }
        if (similar > 1) // deux cartes jumelles, aux noms coupés : impossible de choisir pour l'utilisateur
            path.choices[d].clear();
    }
    if (candidates.size() > 1)
    {
        const auto& picked = isInput ? inputPicked[index] : outputPicked[index];
        const auto isPicked = [&] (AudioDriver d) { return picked == deviceId ((size_t) d, name); };
        if (std::any_of (candidates.begin(), candidates.end(), isPicked))
            std::erase_if (candidates, [&] (AudioDriver d) { return ! isPicked (d); });
        else if (! isInput && index == A1 && knownTiming)
            std::erase_if (candidates, [&] (AudioDriver d) { return knownTiming->buffers[(size_t) d] != audioBlock.load(); });
    }
    if (candidates.size() == 1)
        path.driver = candidates.front();
    return path;
}

void VoicemeeterBackend::pollLevels()
{
    RouterLevels now;
    const auto read = [this] (vmr::Long type, int channel)
    {
        float v = 0.0f;
        return api->getLevel (type, channel, &v) == 0 ? v : 0.0f;
    };
    const auto& edition = *layout.load();
    for (size_t s = 0; s < now.strips.size(); ++s)
        now.strips[s] = edition.hasStrip (s) ? StereoLevel { read (vmr::levelPostMute, edition.firstChannel[s]), read (vmr::levelPostMute, edition.firstChannel[s] + 1) }
                                             : localFaders[s].readLevel();
    for (size_t b = 0; b < now.buses.size(); ++b)
        if (edition.hasBus (b))
            now.buses[b] = { read (vmr::levelOutput, edition.busChannel (b)), read (vmr::levelOutput, edition.busChannel (b) + 1) };

    const std::scoped_lock lock (mutex);
    const auto keepMax = [] (StereoLevel& a, StereoLevel b) { a = { std::max (a.left, b.left), std::max (a.right, b.right) }; };
    for (size_t i = 0; i < now.strips.size(); ++i) keepMax (levels.strips[i], now.strips[i]);
    for (size_t i = 0; i < now.buses.size(); ++i) keepMax (levels.buses[i], now.buses[i]);
}

// --- Thread audio de Voicemeeter ------------------------------------------------------------
vmr::Long C1202_VMR_CALL VoicemeeterBackend::audioCallback (void* user, vmr::Long command, void* data, vmr::Long)
{
    static_cast<VoicemeeterBackend*> (user)->handleAudio (command, data);
    return 0;
}

void VoicemeeterBackend::handleAudio (vmr::Long command, void* data) noexcept
{
    if (command == vmr::change)
    {
        audioChanged.store (true); // relance faite par le thread de scrutation, jamais ici
        return;
    }
    if (command != vmr::bufferIn && command != vmr::bufferOut)
        return;

    auto& buffer = *static_cast<vmr::AudioBuffer*> (data);
    const int n = buffer.numSamples;

    // Tous les canaux sont d'abord recopiés : l'insert doit toujours produire un signal, y compris
    // sur les canaux 3 à 8 (7.1) que la console, stéréo, ne traite pas.
    const int count = std::min<int> ({ buffer.numInputs, buffer.numOutputs, 128 });
    for (int ch = 0; ch < count; ++ch)
        if (buffer.read[ch] != nullptr && buffer.write[ch] != nullptr && buffer.read[ch] != buffer.write[ch])
            std::copy_n (buffer.read[ch], n, buffer.write[ch]);

    auto* console       = processor.load (std::memory_order_acquire);
    const auto* edition = layout.load (std::memory_order_acquire);
    if (command == vmr::bufferIn)
    {
        audioRate.store (buffer.sampleRate, std::memory_order_relaxed);
        audioBlock.store (n, std::memory_order_relaxed);
        audioBlocks.fetch_add (1, std::memory_order_relaxed);
        stripsDone = false;
    }
    if (console == nullptr || edition == nullptr || n > kMaxBlock)
        return;

    const ScopedNoDenormals noDenormals;
    if (command == vmr::bufferIn && count >= edition->inputChannels)
        processInputs (buffer, *edition, *console);
    else if (command == vmr::bufferOut && count >= edition->outputChannels)
        processOutputs (buffer, *edition, *console);
}

void VoicemeeterBackend::processInputs (vmr::AudioBuffer& buffer, const VoicemeeterLayout& edition, IRouterAudioProcessor& console) noexcept
{
    const int n = buffer.numSamples;
    if (faderRate != buffer.sampleRate)
    {
        faderRate = buffer.sampleRate;
        for (auto& f : localFaders)
            f.prepare (faderRate);
        for (auto& h : hush)
        {
            h.prepare (faderRate);
            h.snap (1.0f);
        }
    }

    StripBlock block;
    block.numSamples = n;
    block.sampleRate = buffer.sampleRate;
    for (size_t s = 0; s < block.channels.size(); ++s)
    {
        if (const int first = edition.firstChannel[s]; edition.hasStrip (s))
            block.channels[s] = { buffer.write[first], buffer.write[first + 1] };
        else // rien n'y entre, sauf ce que les platines et le studio y apportent
            for (size_t side = 0; side < 2; ++side)
            {
                block.channels[s][side] = localStrips[s][side].data();
                std::fill_n (block.channels[s][side], n, 0.0f);
            }
        block.faderGain[s] = rtFader[s].load (std::memory_order_relaxed);
        block.audible[s]   = rtAudible[s].load (std::memory_order_relaxed);
    }
    console.processStrips (block);
    stripsDone = true;

    // Voicemeeter ignore le solo d'une voie qu'il n'a pas : c'est à nous de faire taire les siennes.
    for (size_t s = 0; s < hush.size(); ++s)
    {
        auto& h = hush[s];
        h.setTarget (rtHushed[s].load (std::memory_order_relaxed) ? 0.0f : 1.0f);
        if (! edition.hasStrip (s) || (! h.isSmoothing() && h.value() == 1.0f))
            continue;
        const int first = edition.firstChannel[s];
        for (int i = 0; i < n; ++i)
        {
            const float g = h.next();
            for (int ch = first; ch < first + VoicemeeterLayout::stripWidth (s); ++ch)
                buffer.write[ch][i] *= g;
        }
    }
}

void VoicemeeterBackend::processOutputs (vmr::AudioBuffer& buffer, const VoicemeeterLayout& edition, IRouterAudioProcessor& console) noexcept
{
    const int n = buffer.numSamples;
    BusBlock block;
    block.numSamples = n;
    block.sampleRate = buffer.sampleRate;
    for (size_t b = 0; b < block.channels.size(); ++b)
    {
        if (edition.hasBus (b))
            block.channels[b] = { buffer.write[edition.busChannel (b)], buffer.write[edition.busChannel (b) + 1] };
        else // un bus que personne n'écoute
            for (size_t side = 0; side < 2; ++side)
            {
                block.channels[b][side] = localBuses[b][side].data();
                std::fill_n (block.channels[b][side], n, 0.0f);
            }
    }
    if (std::exchange (stripsDone, false))
        for (size_t s = 0; s < localFaders.size(); ++s)
            if (! edition.hasStrip (s))
            {
                RouteMask routes;
                const auto bits = rtRoutes[s].load (std::memory_order_relaxed);
                for (size_t b = 0; b < routes.size(); ++b)
                    routes[b] = (bits >> b & 1u) != 0;
                const float gain = rtAudible[s].load (std::memory_order_relaxed) ? rtFader[s].load (std::memory_order_relaxed) : 0.0f;
                localFaders[s].mix ({ localStrips[s][0].data(), localStrips[s][1].data() }, gain, routes, block);
            }
    console.processBuses (block);
}
} // namespace c1202
