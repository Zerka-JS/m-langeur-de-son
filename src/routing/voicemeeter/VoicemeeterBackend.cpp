#include "VoicemeeterBackend.h"

#include "core/util/Utf16.h"

#include <algorithm>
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
constexpr const char* kLicenseNotice =
    "La licence est gérée par Voicemeeter (donationware). Son API ne communique pas l'état d'activation : "
    "ouvrez Voicemeeter pour le consulter ou enregistrer votre licence.";

// Premier canal de chaque strip dans les 34 canaux d'entrée de Potato.
constexpr std::array<int, kNumStrips> kStripChannel { 0, 2, 4, 6, 8, 10, 18, 26 };
constexpr int busChannel (int bus) { return bus * 8; }

std::string stripName (int s, const char* p) { return "Strip[" + std::to_string (s) + "]." + p; }
std::string busName (int b, const char* p) { return "Bus[" + std::to_string (b) + "]." + p; }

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
} // namespace

VoicemeeterBackend::VoicemeeterBackend (LibraryLoader loader) : load (std::move (loader))
{
    const auto toggle = [] (bool v) { return v ? 1.0f : 0.0f; };
    for (int s = 0; s < kNumStrips; ++s)
    {
        const auto i = (size_t) s;
        bindings.push_back ({ stripName (s, "Gain"), [i] (const RouterParams& p) { return p.strips[i].gainDb; },
                              [i] (RouterParams& p, float v) { p.strips[i].gainDb = std::clamp (v, kFaderMinDb, kFaderMaxDb); }, 0.05f });
        bindings.push_back ({ stripName (s, "Mute"), [=] (const RouterParams& p) { return toggle (p.strips[i].mute); },
                              [i] (RouterParams& p, float v) { p.strips[i].mute = v > 0.5f; }, 0.5f });
        bindings.push_back ({ stripName (s, "Solo"), [=] (const RouterParams& p) { return toggle (p.strips[i].solo); },
                              [i] (RouterParams& p, float v) { p.strips[i].solo = v > 0.5f; }, 0.5f });
        for (int b = 0; b < kNumBuses; ++b)
            bindings.push_back ({ stripName (s, kBusNames[(size_t) b]), [=] (const RouterParams& p) { return toggle (p.strips[i].routes[(size_t) b]); },
                                  [=] (RouterParams& p, float v) { p.strips[i].routes[(size_t) b] = v > 0.5f; }, 0.5f });
    }
    for (int b = 0; b < kNumBuses; ++b)
    {
        const auto i = (size_t) b;
        bindings.push_back ({ busName (b, "Gain"), [i] (const RouterParams& p) { return p.buses[i].gainDb; },
                              [i] (RouterParams& p, float v) { p.buses[i].gainDb = std::clamp (v, kFaderMinDb, kFaderMaxDb); }, 0.05f });
        bindings.push_back ({ busName (b, "Mute"), [=] (const RouterParams& p) { return toggle (p.buses[i].mute); },
                              [i] (RouterParams& p, float v) { p.buses[i].mute = v > 0.5f; }, 0.5f });
    }
    setStatus (RouterState::stopped, {});
}

VoicemeeterBackend::~VoicemeeterBackend() { stop(); }

void VoicemeeterBackend::start (IRouterAudioProcessor& p)
{
    stop();
    processor.store (&p);
    setStatus (RouterState::connecting, "Recherche de Voicemeeter Potato...");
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

void VoicemeeterBackend::queueWrite (std::string name, float value)
{
    const std::scoped_lock lock (mutex);
    for (auto& b : bindings)
        if (b.name == name)
            b.set (known, value); // visible tout de suite par params()
    pendingFloats[std::move (name)] = value;
}

void VoicemeeterBackend::setStripGain (int s, float db) { queueWrite (stripName (s, "Gain"), std::clamp (db, kFaderMinDb, kFaderMaxDb)); }
void VoicemeeterBackend::setStripMute (int s, bool v) { queueWrite (stripName (s, "Mute"), v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setStripSolo (int s, bool v) { queueWrite (stripName (s, "Solo"), v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setRoute (int s, int b, bool v) { queueWrite (stripName (s, kBusNames[(size_t) b]), v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setBusGain (int b, float db) { queueWrite (busName (b, "Gain"), std::clamp (db, kFaderMinDb, kFaderMaxDb)); }
void VoicemeeterBackend::setBusMute (int b, bool v) { queueWrite (busName (b, "Mute"), v ? 1.0f : 0.0f); }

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
    // Identifiant : « api:nom », ex. « wdm:Haut-parleurs (Realtek) ».
    const std::scoped_lock lock (mutex);
    const auto assign = [this] (std::string prefix, const std::string& id, std::string& current)
    {
        if (id == current)
            return;
        current = id;
        const auto colon = id.find (':');
        if (colon != std::string::npos)
            pendingStrings[prefix + "device." + id.substr (0, colon)] = id.substr (colon + 1);
        else if (id.empty())
            pendingStrings[prefix + "device.wdm"] = "";
    };
    for (int i = 0; i < kNumHardwareStrips; ++i)
        assign (stripName (i, ""), wanted.inputs[(size_t) i], assigned.inputs[(size_t) i]);
    for (int i = 0; i < kNumHardwareBuses; ++i)
        assign (busName (i, ""), wanted.outputs[(size_t) i], assigned.outputs[(size_t) i]);
}

bool VoicemeeterBackend::repair (RepairAction action)
{
    const std::scoped_lock lock (mutex);
    switch (action)
    {
        case RepairAction::launchEngine:       launchRequested  = true; return true;
        case RepairAction::showEngine:         showRequested    = true; return true;
        case RepairAction::restartAudioEngine: restartRequested = true; return true;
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
        items.push_back ({ error, "Voicemeeter Potato", s.message + " Installez-le puis redémarrez Windows : ses périphériques virtuels "
                                                                   "n'apparaissent qu'après redémarrage.", RepairAction::openDownloadPage });
        return items;
    }
    if (s.state == RouterState::engineNotRunning || s.state == RouterState::connecting || s.state == RouterState::error)
    {
        items.push_back ({ error, "Voicemeeter Potato", s.message.empty() ? "Voicemeeter n'est pas lancé." : s.message, RepairAction::launchEngine });
        return items;
    }
    if (s.state == RouterState::wrongEdition)
    {
        items.push_back ({ error, "Édition de Voicemeeter", s.message, RepairAction::launchEngine });
        return items;
    }

    items.push_back ({ ok, "Voicemeeter Potato", "Connecté, version " + s.engineVersion + "." });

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

    items.push_back (a1Device.empty()
        ? DiagnosticItem { error, "Sortie A1", "Aucun périphérique choisi. A1 donne l'horloge : sans lui, Voicemeeter ne traite aucun son.", RepairAction::showEngine }
        : DiagnosticItem { ok, "Sortie A1", a1Device });

    if (! audioProblem.empty())
        items.push_back ({ error, "Flux audio", audioProblem, RepairAction::restartAudioEngine });
    else if (s.state == RouterState::connectedNoAudio)
        items.push_back ({ warning, "Flux audio", "Aucun bloc audio reçu.", RepairAction::restartAudioEngine });
    else
        items.push_back ({ ok, "Flux audio", std::to_string ((int) s.sampleRate) + " Hz, blocs de " + std::to_string (s.blockSize)
                                             + " échantillons. En cas de craquements, augmentez le buffer du pilote de A1 dans le menu de Voicemeeter." });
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
    currentStatus.engineName = "Voicemeeter Potato";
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
        bool launch = false, show = false, restart = false;
        {
            const std::scoped_lock lock (mutex);
            launch  = std::exchange (launchRequested, false);
            show    = std::exchange (showRequested, false);
            restart = std::exchange (restartRequested, false);
        }
        if (launch && api->runVoicemeeter (vmr::launchPotato64) != 0 && api->runVoicemeeter (vmr::launchPotato32) != 0)
            setStatus (RouterState::engineNotRunning, "Voicemeeter Potato n'a pas pu être lancé.");

        const auto dirty = api->isParametersDirty();
        if (dirty < 0)
        {
            if (connected)
                disconnect (RouterState::engineNotRunning, "Voicemeeter a été fermé. Reconnexion automatique à son retour.");
            else if (status().state != RouterState::engineNotRunning)
                setStatus (RouterState::engineNotRunning, "Voicemeeter Potato n'est pas lancé.");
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
        if (restart)
            api->setParameterFloat (arg ("Command.Restart"), 1.0f);

        if (dirty > 0)
        {
            readParameters (false);
            readDevices();
        }
        flushWrites();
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
    if (type != vmr::editionPotato)
    {
        setStatus (RouterState::wrongEdition, std::string ("Voicemeeter ") + (type == 2 ? "Banana" : "Standard")
                                                  + " est lancé, mais la console a besoin des 8 strips et 8 bus de Potato. Fermez-le puis lancez Potato.");
        return false;
    }
    api->getVoicemeeterVersion (&version);
    {
        const std::scoped_lock lock (mutex);
        const auto v = (std::uint32_t) version;
        currentStatus.engineVersion = std::to_string (v >> 24) + "." + std::to_string ((v >> 16) & 255) + "."
                                    + std::to_string ((v >> 8) & 255) + "." + std::to_string (v & 255);
    }
    readParameters (true);
    readDevices();
    startAudio();
    setStatus (RouterState::connectedNoAudio, "Connecté, en attente du flux audio.");
    connections.fetch_add (1);
    return true;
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
    }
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
    std::map<std::string, float> floats;
    std::map<std::string, std::string> strings;
    {
        const std::scoped_lock lock (mutex);
        floats.swap (pendingFloats);
        strings.swap (pendingStrings);
    }
    const auto now = Clock::now();
    for (auto& b : bindings)
        if (const auto it = floats.find (b.name); it != floats.end())
        {
            api->setParameterFloat (arg (b.name), it->second);
            b.lastWrite = now;
        }
    for (const auto& [name, value] : strings)
    {
        auto text = utf8ToUtf16 (value);
        api->setParameterStringW (arg (name), text.data());
    }

    const std::scoped_lock lock (mutex);
    const auto audible = audibleStrips (known.strips);
    for (size_t s = 0; s < rtFader.size(); ++s)
    {
        rtFader[s].store (faderGain (known.strips[s].gainDb), std::memory_order_relaxed);
        rtAudible[s].store (audible[s], std::memory_order_relaxed);
    }
}

void VoicemeeterBackend::readParameters (bool initial)
{
    const auto now = Clock::now();
    for (auto& b : bindings)
    {
        // Juste après une écriture, l'API peut encore rendre l'ancienne valeur : la prendre pour un
        // changement fait dans Voicemeeter ferait sauter le fader que l'utilisateur est en train de bouger.
        if (! initial && now - b.lastWrite < kWriteHoldOff)
            continue;
        float value = 0.0f;
        if (api->getParameterFloat (arg (b.name), &value) != 0)
            continue;
        const std::scoped_lock lock (mutex);
        if (pendingFloats.contains (b.name))
            continue;
        if (initial || std::abs (b.get (known) - value) > b.tolerance)
            b.set (known, value);
    }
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
    const auto a1 = readString (*api, "Bus[0].device.name");

    const std::scoped_lock lock (mutex);
    deviceList = std::move (found);
    a1Device   = a1;
}

void VoicemeeterBackend::pollLevels()
{
    RouterLevels now;
    const auto read = [this] (vmr::Long type, int channel)
    {
        float v = 0.0f;
        return api->getLevel (type, channel, &v) == 0 ? v : 0.0f;
    };
    for (size_t s = 0; s < now.strips.size(); ++s)
        now.strips[s] = { read (vmr::levelPostMute, kStripChannel[s]), read (vmr::levelPostMute, kStripChannel[s] + 1) };
    for (size_t b = 0; b < now.buses.size(); ++b)
        now.buses[b] = { read (vmr::levelOutput, busChannel ((int) b)), read (vmr::levelOutput, busChannel ((int) b) + 1) };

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

    auto* console = processor.load (std::memory_order_acquire);
    if (command == vmr::bufferIn)
    {
        audioRate.store (buffer.sampleRate, std::memory_order_relaxed);
        audioBlock.store (n, std::memory_order_relaxed);
        audioBlocks.fetch_add (1, std::memory_order_relaxed);
        if (console == nullptr || count < kStripChannel.back() + 2)
            return;

        StripBlock block;
        block.numSamples = n;
        block.sampleRate = buffer.sampleRate;
        for (size_t s = 0; s < kStripChannel.size(); ++s)
        {
            block.channels[s]  = { buffer.write[kStripChannel[s]], buffer.write[kStripChannel[s] + 1] };
            block.faderGain[s] = rtFader[s].load (std::memory_order_relaxed);
            block.audible[s]   = rtAudible[s].load (std::memory_order_relaxed);
        }
        console->processStrips (block);
    }
    else if (console != nullptr && count >= busChannel (kNumBuses - 1) + 2)
    {
        BusBlock block;
        block.numSamples = n;
        block.sampleRate = buffer.sampleRate;
        for (int b = 0; b < kNumBuses; ++b)
            block.channels[(size_t) b] = { buffer.write[busChannel (b)], buffer.write[busChannel (b) + 1] };
        console->processBuses (block);
    }
}
} // namespace c1202
