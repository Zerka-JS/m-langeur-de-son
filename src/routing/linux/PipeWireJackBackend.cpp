#include "PipeWireJackBackend.h"

#include <cerrno>
#include <chrono>
#include <spawn.h>
#include <sys/wait.h>
#include <utility>

extern char** environ;

namespace c1202
{
using namespace std::chrono_literals;
using linuxaudio::AudioGraph;

namespace
{
int runCommand (std::initializer_list<const char*> arguments)
{
    std::vector<char*> argv;
    for (const auto* a : arguments)
        argv.push_back (const_cast<char*> (a));
    argv.push_back (nullptr);

    pid_t pid = 0;
    if (posix_spawnp (&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0)
        return -1;
    int status = 0;
    while (waitpid (pid, &status, 0) < 0)
        if (errno != EINTR)
            return -1;
    return WIFEXITED (status) ? WEXITSTATUS (status) : -1;
}

// Services utilisateur standard : aucun droit administrateur, aucune configuration modifiée.
bool startAudioServices()
{
    return runCommand ({ "systemctl", "--user", "--quiet", "start", "pipewire.service", "wireplumber.service" }) == 0;
}
} // namespace

RouterCapabilities PipeWireJackBackend::capabilities() const
{
    const std::scoped_lock lock (mutex);
    return { true, graph != nullptr && graph->providesVirtualDevices(), true };
}

void PipeWireJackBackend::start (IRouterAudioProcessor& p)
{
    stop();
    mix.setProcessor (&p);
    setStatus (RouterState::connecting, "Connexion au serveur audio...");
    thread = std::jthread ([this] (std::stop_token token) { run (token); });
}

void PipeWireJackBackend::stop()
{
    thread = {};
    mix.setProcessor (nullptr);
    setStatus (RouterState::stopped, {});
}

RouterStatus PipeWireJackBackend::status() const
{
    const std::scoped_lock lock (mutex);
    auto s = currentStatus;
    s.sampleRate = mix.sampleRate();
    s.blockSize  = mix.blockSize();
    if (graph != nullptr)
        s.xruns = graph->xruns();
    return s;
}

std::vector<AudioDevice> PipeWireJackBackend::devices() const
{
    const std::scoped_lock lock (mutex);
    return graph != nullptr ? graph->devices() : std::vector<AudioDevice>();
}

DeviceAssignments PipeWireJackBackend::deviceAssignments() const
{
    const std::scoped_lock lock (mutex);
    return assignments;
}

void PipeWireJackBackend::setDeviceAssignments (const DeviceAssignments& wanted)
{
    const std::scoped_lock lock (mutex);
    assignments = wanted;
    if (graph != nullptr)
        graph->setAssignments (wanted);
}

bool PipeWireJackBackend::repair (RepairAction action)
{
    if (action != RepairAction::launchEngine && action != RepairAction::restartAudioEngine)
        return false;
    const std::scoped_lock lock (mutex);
    startServicesRequested = true;
    return true;
}

void PipeWireJackBackend::setStatus (RouterState state, std::string message)
{
    const std::scoped_lock lock (mutex);
    currentStatus.state   = state;
    currentStatus.message = std::move (message);
    currentStatus.engineName    = graph != nullptr ? graph->engineName() : "PipeWire / JACK";
    currentStatus.engineVersion = graph != nullptr ? graph->engineVersion() : std::string();
}

std::shared_ptr<AudioGraph> PipeWireJackBackend::tryOpen (std::string& error)
{
    error.clear();
    // PipeWire d'abord. JACK ensuite, pour les systèmes qui n'ont que lui.
    for (auto create : { &linuxaudio::createPipeWireGraph, &linuxaudio::createJackGraph })
    {
        std::shared_ptr<AudioGraph> candidate = create();
        if (candidate == nullptr)
            continue;
        std::string reason;
        if (candidate->open (mix, reason))
            return candidate;
        error += (error.empty() ? "" : " ") + candidate->engineName() + " : " + reason;
    }
    if (error.empty())
        error = "Aucun serveur audio pris en charge n'est installé (PipeWire ou JACK).";
    return nullptr;
}

void PipeWireJackBackend::run (std::stop_token token)
{
    const auto sleep = [&token] (std::chrono::milliseconds d)
    {
        for (; d.count() > 0 && ! token.stop_requested(); d -= 20ms)
            std::this_thread::sleep_for (20ms);
    };

    bool servicesTried = false;
    auto retry = 500ms;
    while (! token.stop_requested())
    {
        std::string error;
        auto opened = tryOpen (error);

        bool startServices = false;
        {
            const std::scoped_lock lock (mutex);
            startServices = std::exchange (startServicesRequested, false);
        }
        if (opened == nullptr && (! servicesTried || startServices))
        {
            // Une seule tentative automatique, puis à la demande depuis l'assistant.
            servicesTried = true;
            if (startAudioServices())
            {
                sleep (500ms);
                opened = tryOpen (error);
            }
        }
        if (opened == nullptr)
        {
            setStatus (RouterState::engineNotRunning, error);
            sleep (retry);
            retry = std::min<std::chrono::milliseconds> (retry * 2, 4000ms);
            continue;
        }

        {
            const std::scoped_lock lock (mutex);
            graph = opened;
            graph->setAssignments (assignments);
        }
        retry = 500ms;
        connections.fetch_add (1);
        setStatus (RouterState::connectedNoAudio, "Connecté, en attente du flux audio.");

        auto lastBlocks = mix.processedBlocks();
        auto lastProgress = std::chrono::steady_clock::now();
        while (! token.stop_requested() && opened->isAlive())
        {
            sleep (100ms);
            const auto now = std::chrono::steady_clock::now();
            const auto blocks = mix.processedBlocks();
            const auto state = status().state;
            if (blocks != lastBlocks)
            {
                lastBlocks   = blocks;
                lastProgress = now;
                if (state != RouterState::running)
                    setStatus (RouterState::running, {});
            }
            else if (now - lastProgress > 1500ms && state == RouterState::running)
                setStatus (RouterState::connectedNoAudio, "Le serveur audio ne fait plus tourner le graphe.");
        }

        {
            const std::scoped_lock lock (mutex);
            graph.reset();
        }
        const bool lost = ! token.stop_requested();
        opened.reset(); // ferme proprement la connexion et retire les périphériques virtuels
        if (lost)
            setStatus (RouterState::connecting, "Serveur audio perdu, reconnexion...");
    }
}

std::vector<DiagnosticItem> PipeWireJackBackend::diagnose()
{
    using enum DiagnosticItem::Severity;
    const auto s = status();
    std::vector<DiagnosticItem> items;

    if (! s.isConnected())
    {
        items.push_back ({ error, "Serveur audio", s.message.empty() ? "Aucun serveur audio joignable." : s.message, RepairAction::launchEngine });
        items.push_back ({ info, "Vérifier à la main", "systemctl --user status pipewire wireplumber" });
        return items;
    }

    items.push_back ({ ok, "Serveur audio", s.engineName + " " + s.engineVersion });
    items.push_back (s.state == RouterState::running
        ? DiagnosticItem { ok, "Flux audio", std::to_string ((int) s.sampleRate) + " Hz, blocs de " + std::to_string (s.blockSize) + " échantillons, "
                                                 + std::to_string (s.xruns) + " décrochage(s)." }
        : DiagnosticItem { warning, "Flux audio", s.message });

    items.push_back (capabilities().providesVirtualDevices
        ? DiagnosticItem { ok, "Périphériques virtuels", "3 entrées et 3 sorties virtuelles visibles par toutes les applications." }
        : DiagnosticItem { warning, "Périphériques virtuels", "Sous JACK seul, les entrées virtuelles sont des ports JACK : les applications "
                                                              "de bureau ne les voient pas. Installez PipeWire pour les obtenir." });

    bool anyOutput = false, anyInput = false;
    for (const auto& d : devices())
        (d.isInput ? anyInput : anyOutput) = true;
    items.push_back (anyOutput ? DiagnosticItem { ok, "Sortie physique", "Au moins une sortie détectée." }
                               : DiagnosticItem { error, "Sortie physique", "Aucune carte son détectée : A1 à A5 resteront muettes.", RepairAction::openSystemSoundSettings });
    items.push_back (anyInput ? DiagnosticItem { ok, "Entrée physique", "Au moins une entrée détectée." }
                              : DiagnosticItem { warning, "Entrée physique", "Aucun micro ni entrée ligne détecté." });
    return items;
}
} // namespace c1202
