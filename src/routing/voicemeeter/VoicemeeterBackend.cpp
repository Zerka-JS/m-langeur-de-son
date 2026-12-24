#include "VoicemeeterBackend.h"

#include "core/util/Utf16.h"

#include <algorithm>
#include <cmath>
#include <tuple>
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

// Où trouver, dans chaque édition, les strips et les bus de la console. Source : VoicemeeterRemote.h,
// « STRIP/BUS INDEX ASSIGNMENT » et « CHANNEL ASSIGNMENT ». Le nombre de canaux reçus ne permet pas
// de deviner l'édition : d'après le manuel, Banana peut en recevoir 34 et n'en utiliser que 22.
struct VoicemeeterBackend::Edition
{
    vmr::Long type;
    const char* name;
    RouterLayout layout;
    std::array<int, kNumStrips> strip, stripChannel; // numéro dans l'API, premier canal d'entrée ; -1 si absent
    std::array<int, kNumBuses> bus;

    static constexpr int busChannel (int apiBus) { return apiBus * 8; }
    static const Edition* find (vmr::Long type)
    {
        static constexpr std::array<Edition, 2> all {{
            { vmr::editionPotato, "Voicemeeter Potato", {}, { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 2, 4, 6, 8, 10, 18, 26 }, { 0, 1, 2, 3, 4, 5, 6, 7 } },
            { vmr::editionBanana, "Voicemeeter Banana", kBananaLayout, { 0, 1, 2, -1, -1, 3, 4, -1 }, { 0, 2, 4, -1, -1, 6, 14, -1 }, { 0, 1, 2, -1, -1, 3, 4, -1 } },
        }};
        for (const auto& e : all)
            if (e.type == type)
                return &e;
        return nullptr;
    }
};

VoicemeeterBackend::VoicemeeterBackend (LibraryLoader loader) : load (std::move (loader)) { setStatus (RouterState::stopped, {}); }

void VoicemeeterBackend::use (const Edition* chosen)
{
    const std::scoped_lock lock (mutex);
    edition.store (chosen);
    bindings.clear();
    pendingFloats.clear();
    known = {};
    currentStatus.layout = chosen != nullptr ? chosen->layout : RouterLayout {};
    currentStatus.engineVersion.clear();
    if (chosen == nullptr)
        return;

    const auto toggle = [] (bool v) { return v ? 1.0f : 0.0f; };
    for (size_t i = 0; i < chosen->strip.size(); ++i)
    {
        const int s = chosen->strip[i];
        if (s < 0)
            continue;
        bindings.push_back ({ stripName (s, "Gain"), [i] (const RouterParams& p) { return p.strips[i].gainDb; },
                              [i] (RouterParams& p, float v) { p.strips[i].gainDb = std::clamp (v, kFaderMinDb, kFaderMaxDb); }, 0.05f });
        bindings.push_back ({ stripName (s, "Mute"), [=] (const RouterParams& p) { return toggle (p.strips[i].mute); },
                              [i] (RouterParams& p, float v) { p.strips[i].mute = v > 0.5f; }, 0.5f });
        bindings.push_back ({ stripName (s, "Solo"), [=] (const RouterParams& p) { return toggle (p.strips[i].solo); },
                              [i] (RouterParams& p, float v) { p.strips[i].solo = v > 0.5f; }, 0.5f });
        for (size_t b = 0; b < chosen->bus.size(); ++b)
            if (chosen->bus[b] >= 0)
                bindings.push_back ({ stripName (s, kBusNames[b]), [=] (const RouterParams& p) { return toggle (p.strips[i].routes[b]); },
                                      [=] (RouterParams& p, float v) { p.strips[i].routes[b] = v > 0.5f; }, 0.5f });
    }
    for (size_t i = 0; i < chosen->bus.size(); ++i)
    {
        const int b = chosen->bus[i];
        if (b < 0)
            continue;
        bindings.push_back ({ busName (b, "Gain"), [i] (const RouterParams& p) { return p.buses[i].gainDb; },
                              [i] (RouterParams& p, float v) { p.buses[i].gainDb = std::clamp (v, kFaderMinDb, kFaderMaxDb); }, 0.05f });
        bindings.push_back ({ busName (b, "Mute"), [=] (const RouterParams& p) { return toggle (p.buses[i].mute); },
                              [i] (RouterParams& p, float v) { p.buses[i].mute = v > 0.5f; }, 0.5f });
    }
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

// Sans effet tant que l'édition est inconnue (Voicemeeter fera foi à la connexion) ou si elle n'a pas
// ce strip ou ce bus.
void VoicemeeterBackend::writeStrip (int s, const char* parameter, float value)
{
    const std::scoped_lock lock (mutex);
    if (const auto* e = edition.load(); e != nullptr && e->layout.hasStrip (s))
        queueWrite (stripName (e->strip[(size_t) s], parameter), value);
}

void VoicemeeterBackend::writeBus (int b, const char* parameter, float value)
{
    const std::scoped_lock lock (mutex);
    if (const auto* e = edition.load(); e != nullptr && e->layout.hasBus (b))
        queueWrite (busName (e->bus[(size_t) b], parameter), value);
}

void VoicemeeterBackend::queueWrite (std::string name, float value)
{
    for (auto& b : bindings)
        if (b.name == name)
        {
            b.set (known, value); // visible tout de suite par params()
            pendingFloats[std::move (name)] = value;
            return;
        }
}

void VoicemeeterBackend::setStripGain (int s, float db) { writeStrip (s, "Gain", std::clamp (db, kFaderMinDb, kFaderMaxDb)); }
void VoicemeeterBackend::setStripMute (int s, bool v) { writeStrip (s, "Mute", v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setStripSolo (int s, bool v) { writeStrip (s, "Solo", v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setRoute (int s, int b, bool v) { writeStrip (s, kBusNames[(size_t) b], v ? 1.0f : 0.0f); }
void VoicemeeterBackend::setBusGain (int b, float db) { writeBus (b, "Gain", std::clamp (db, kFaderMinDb, kFaderMaxDb)); }
void VoicemeeterBackend::setBusMute (int b, bool v) { writeBus (b, "Mute", v ? 1.0f : 0.0f); }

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
    // Envoyé à la connexion, quand l'édition est connue.
    const std::scoped_lock lock (mutex);
    const auto assign = [this] (bool input, int index, const std::string& id, std::string& current)
    {
        if (id != current)
            pendingDevices[{ input, index }] = current = id;
    };
    for (int i = 0; i < kNumHardwareStrips; ++i)
        assign (true, i, wanted.inputs[(size_t) i], assigned.inputs[(size_t) i]);
    for (int i = 0; i < kNumHardwareBuses; ++i)
        assign (false, i, wanted.outputs[(size_t) i], assigned.outputs[(size_t) i]);
}

bool VoicemeeterBackend::repair (RepairAction action)
{
    const std::scoped_lock lock (mutex);
    switch (action)
    {
        case RepairAction::launchEngine:
        case RepairAction::launchPotato:       launchRequested  = vmr::editionPotato; return true;
        case RepairAction::launchBanana:       launchRequested  = vmr::editionBanana; return true;
        case RepairAction::showEngine:         showRequested    = true; return true;
        case RepairAction::restartAudioEngine: restartRequested = true; return true;
        case RepairAction::openPotatoPage:
        case RepairAction::openBananaPage:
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
        items.push_back ({ error, "Voicemeeter", s.message + " Installez l'une des deux éditions ci-dessous puis redémarrez Windows : ses "
                                                            "périphériques virtuels n'apparaissent qu'après redémarrage." });
        items.push_back ({ info, "Voicemeeter Potato", "5 entrées matérielles, 3 virtuelles, 8 bus : toute la console.", RepairAction::openPotatoPage });
        items.push_back ({ info, "Voicemeeter Banana", "3 entrées matérielles, 2 virtuelles, 5 bus : voies 1 à 3, 7/8 et 9/10.", RepairAction::openBananaPage });
        return items;
    }
    if (! s.isConnected())
    {
        items.push_back ({ error, "Voicemeeter", s.message.empty() ? "Voicemeeter n'est pas lancé." : s.message });
        const bool unknown = ! system.potatoInstalled && ! system.bananaInstalled;
        if (system.potatoInstalled || unknown)
            items.push_back ({ info, "Voicemeeter Potato", "Toute la console.", RepairAction::launchPotato });
        if (system.bananaInstalled || unknown)
            items.push_back ({ info, "Voicemeeter Banana", "Voies 1 à 3, 7/8 et 9/10, bus A1 à A3, B1 et B2.", RepairAction::launchBanana });
        return items;
    }

    items.push_back ({ ok, s.engineName, "Connecté, version " + s.engineVersion + "." });
    if (s.layout == kBananaLayout)
        items.push_back ({ info, "Ce que Banana n'a pas", "Entrées 4 et 5, VAIO 3, bus A4, A5 et B3 : ils sont grisés. Pour garder une voie grisée, "
                                                         "choisissez-lui une autre entrée. Vos scènes restent valables avec Potato." });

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
    const auto* e = edition.load();
    currentStatus.engineName = e != nullptr ? e->name : "Voicemeeter";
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
        vmr::Long launch = 0;
        bool show = false, restart = false;
        {
            const std::scoped_lock lock (mutex);
            launch  = std::exchange (launchRequested, 0);
            show    = std::exchange (showRequested, false);
            restart = std::exchange (restartRequested, false);
        }
        if (launch != 0 && api->runVoicemeeter (launch + vmr::kLaunch64Bit) != 0 && api->runVoicemeeter (launch) != 0)
            setStatus (RouterState::engineNotRunning, std::string (Edition::find (launch)->name) + " n'a pas pu être lancé.");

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

        // Une autre édition a pu prendre la place de la précédente entre deux lectures.
        if (vmr::Long type = 0; connected && api->getVoicemeeterType (&type) == 0 && Edition::find (type) != edition.load())
        {
            disconnect (RouterState::connecting, "Une autre édition de Voicemeeter a été lancée.");
            connected = false;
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
    const auto* found = Edition::find (type);
    if (found != edition.load())
        use (found);
    if (found == nullptr)
    {
        setStatus (RouterState::wrongEdition, "Voicemeeter Standard est lancé, mais la console a besoin de Banana ou de Potato. Fermez-le, puis lancez l'un des deux.");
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
    connections.fetch_add (1); // avant l'état : qui voit « connecté » voit aussi la nouvelle connexion
    setStatus (RouterState::connectedNoAudio, "Connecté, en attente du flux audio.");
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
    std::vector<std::tuple<bool, int, std::string>> chosenDevices;
    const auto* e = edition.load();
    {
        const std::scoped_lock lock (mutex);
        floats.swap (pendingFloats);
        std::erase_if (pendingDevices, [&] (const auto& item)
        {
            const auto [input, index] = item.first;
            if (e == nullptr || ! (input ? e->layout.hasStrip (index) : e->layout.hasBus (index)))
                return false; // attendra une édition qui a cette entrée ou cette sortie
            chosenDevices.emplace_back (input, index, item.second);
            return true;
        });
    }
    const auto now = Clock::now();
    for (auto& b : bindings)
        if (const auto it = floats.find (b.name); it != floats.end())
        {
            api->setParameterFloat (arg (b.name), it->second);
            b.lastWrite = now;
        }
    for (const auto& [input, index, id] : chosenDevices)
    {
        // Identifiant : « api:nom », ex. « wdm:Haut-parleurs (Realtek) ». Vide : aucun périphérique.
        const auto colon = id.find (':');
        if (colon == std::string::npos && ! id.empty())
            continue;
        const auto parameter = "device." + (id.empty() ? "wdm" : id.substr (0, colon));
        const auto name = input ? stripName (e->strip[(size_t) index], parameter.c_str()) : busName (e->bus[(size_t) index], parameter.c_str());
        auto text = utf8ToUtf16 (id.empty() ? id : id.substr (colon + 1));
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
    const auto* e = edition.load();
    if (e == nullptr)
        return;
    RouterLevels now;
    const auto read = [this] (vmr::Long type, int channel)
    {
        float v = 0.0f;
        return api->getLevel (type, channel, &v) == 0 ? v : 0.0f;
    };
    for (size_t s = 0; s < now.strips.size(); ++s)
        if (const int c = e->stripChannel[s]; c >= 0)
            now.strips[s] = { read (vmr::levelPostMute, c), read (vmr::levelPostMute, c + 1) };
    for (size_t b = 0; b < now.buses.size(); ++b)
        if (const int c = Edition::busChannel (e->bus[b]); c >= 0)
            now.buses[b] = { read (vmr::levelOutput, c), read (vmr::levelOutput, c + 1) };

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
    const auto* e = edition.load (std::memory_order_acquire);
    // Paire de canaux d'un strip ou d'un bus, nulle s'il n'existe pas dans cette édition.
    const auto stereo = [&buffer, count] (int channel) -> std::array<float*, 2>
    {
        if (channel < 0 || channel + 1 >= count || buffer.write[channel] == nullptr || buffer.write[channel + 1] == nullptr)
            return {};
        return { buffer.write[channel], buffer.write[channel + 1] };
    };
    if (command == vmr::bufferIn)
    {
        audioRate.store (buffer.sampleRate, std::memory_order_relaxed);
        audioBlock.store (n, std::memory_order_relaxed);
        audioBlocks.fetch_add (1, std::memory_order_relaxed);
        if (console == nullptr || e == nullptr)
            return;

        StripBlock block;
        block.numSamples = n;
        block.sampleRate = buffer.sampleRate;
        for (size_t s = 0; s < block.channels.size(); ++s)
        {
            block.channels[s]  = stereo (e->stripChannel[s]);
            block.faderGain[s] = rtFader[s].load (std::memory_order_relaxed);
            block.audible[s]   = rtAudible[s].load (std::memory_order_relaxed);
        }
        console->processStrips (block);
    }
    else if (console != nullptr && e != nullptr)
    {
        BusBlock block;
        block.numSamples = n;
        block.sampleRate = buffer.sampleRate;
        for (size_t b = 0; b < block.channels.size(); ++b)
            block.channels[b] = stereo (Edition::busChannel (e->bus[b]));
        console->processBuses (block);
    }
}
} // namespace c1202
