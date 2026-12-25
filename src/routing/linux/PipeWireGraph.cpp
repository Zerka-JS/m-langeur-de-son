#include "AudioGraph.h"

#if ! C1202_HAVE_PIPEWIRE

namespace c1202::linuxaudio
{
std::unique_ptr<AudioGraph> createPipeWireGraph() { return nullptr; }
}

#else

// Les en-têtes SPA/PipeWire sont du C : ils déclenchent ces avertissements en C++ strict.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wold-style-cast"
#include <pipewire/extensions/metadata.h>
#include <pipewire/filter.h>
#include <pipewire/pipewire.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <utility>

namespace c1202::linuxaudio
{
namespace
{
constexpr const char* kFilterName = "console1202";
constexpr std::array<const char*, kNumVirtualStrips> kSinkNames { "console1202.vaio", "console1202.aux", "console1202.vaio3" };
constexpr std::array<const char*, kNumVirtualBuses> kSourceNames { "console1202.b1", "console1202.b2", "console1202.b3" };

// Taille de bloc demandée. PipeWire peut l'ajuster ; la variable d'environnement PIPEWIRE_LATENCY
// permet de la remplacer sans recompiler.
constexpr const char* kRequestedLatency = "512/48000";

struct Node { std::string name, description, mediaClass; int priority = 0; };
struct Port { uint32_t node = 0; int index = 0; bool isOutput = false; std::string name; };
using LinkKey = std::pair<uint32_t, uint32_t>; // port de sortie, port d'entrée

std::string lookup (const spa_dict* dict, const char* key)
{
    const char* value = dict != nullptr ? spa_dict_lookup (dict, key) : nullptr;
    return value != nullptr ? value : "";
}

int lookupInt (const spa_dict* dict, const char* key) { return std::atoi (lookup (dict, key).c_str()); }

class PipeWireGraph final : public AudioGraph
{
public:
    ~PipeWireGraph() override { close(); }

    bool open (RouterMixEngine&, std::string& error) override;
    bool isAlive() const override { return alive.load(); }
    std::string engineName() const override { return "PipeWire"; }
    std::string engineVersion() const override { return version; }
    bool providesVirtualDevices() const override { return true; }
    std::vector<AudioDevice> devices() const override;
    void setAssignments (const DeviceAssignments&) override;
    std::uint32_t xruns() const override { return xrunCount.load(); }

private:
    void close();
    bool createObjects (std::string& error);
    pw_proxy* createVirtualNode (const char* name, const char* description, const char* mediaClass);

    // Appelées dans la boucle PipeWire.
    void onGlobal (uint32_t id, const char* type, const spa_dict*);
    void onGlobalRemoved (uint32_t id);
    void scheduleLinking();
    void updateLinks();
    void linkStereo (std::set<LinkKey>& wanted, uint32_t fromNode, uint32_t toNode, const std::array<std::string, 2>& filterPorts, bool filterIsSource);
    std::vector<uint32_t> portsOf (uint32_t node, bool outputs) const;
    uint32_t findDevice (const std::string& wantedName, bool automatic, bool input) const;
    static bool isOwnName (const std::string& name) { return name.rfind (kFilterName, 0) == 0; }

    void process (spa_io_position*) noexcept; // thread temps réel

    RouterMixEngine* mix = nullptr;
    pw_thread_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    pw_registry* registry = nullptr;
    pw_filter* filter = nullptr;
    pw_proxy* metadata = nullptr;
    spa_source* timer = nullptr;
    spa_hook coreHook {}, registryHook {}, filterHook {}, metadataHook {};
    std::array<pw_proxy*, kNumVirtualStrips> sinks {};
    std::array<pw_proxy*, kNumVirtualBuses> sources {};
    std::array<void*, RouterMixEngine::kNumInputs> inputPorts {};
    std::array<void*, RouterMixEngine::kNumOutputs> outputPorts {};

    std::map<uint32_t, Node> nodes;
    std::map<uint32_t, Port> ports;
    std::map<LinkKey, pw_proxy*> links;
    std::string defaultSink, defaultSource;
    DeviceAssignments assignments;

    std::string version;
    std::atomic<bool> alive { false };
    bool synced = false;
    std::atomic<std::uint32_t> xrunCount { 0 };
    std::uint64_t lastXrun = 0;

    mutable std::mutex deviceMutex;
    std::vector<AudioDevice> deviceList;
};

std::string filterPortName (bool input, int index)
{
    const std::string side = index % 2 == 0 ? "_L" : "_R";
    return input ? "strip" + std::to_string (index / 2 + 1) + side : "bus" + std::string (kBusNames[(size_t) index / 2]) + side;
}

// --- Ouverture et fermeture -----------------------------------------------------------------
bool PipeWireGraph::open (RouterMixEngine& engine, std::string& error)
{
    static std::once_flag once;
    std::call_once (once, [] { pw_init (nullptr, nullptr); });

    mix  = &engine;
    loop = pw_thread_loop_new (kFilterName, nullptr);
    if (loop == nullptr)
    {
        error = "création de la boucle impossible.";
        return false;
    }
    // client-rt.conf charge le module qui donne la priorité temps réel au thread audio.
    context = pw_context_new (pw_thread_loop_get_loop (loop), pw_properties_new (PW_KEY_CONFIG_NAME, "client-rt.conf", nullptr), 0);
    if (context == nullptr || pw_thread_loop_start (loop) < 0)
    {
        error = "initialisation impossible.";
        return false;
    }

    pw_thread_loop_lock (loop);
    const bool ok = createObjects (error);
    if (ok)
    {
        // Attend la réponse du serveur à toutes les demandes précédentes, 5 s au plus.
        pw_core_sync (core, PW_ID_CORE, 0);
        while (! synced && alive.load())
            if (pw_thread_loop_timed_wait (loop, 5) != 0)
                break;
    }
    const bool success = ok && synced && alive.load();
    pw_thread_loop_unlock (loop);
    if (ok && ! success)
        error = "le serveur ne répond pas.";
    return success;
}

bool PipeWireGraph::createObjects (std::string& error)
{
    core = pw_context_connect (context, pw_properties_new (PW_KEY_APP_NAME, "Console 1202", PW_KEY_APP_ID, "console1202", nullptr), 0);
    if (core == nullptr)
    {
        error = std::string ("démon injoignable (") + std::strerror (errno) + ").";
        return false;
    }
    alive = true;

    static const pw_core_events coreEvents = []
    {
        pw_core_events e {};
        e.version = PW_VERSION_CORE_EVENTS;
        e.info    = [] (void* self, const pw_core_info* info) { static_cast<PipeWireGraph*> (self)->version = info->version; };
        e.done    = [] (void* self, uint32_t id, int)
        {
            auto& g = *static_cast<PipeWireGraph*> (self);
            if (id == PW_ID_CORE)
                g.synced = true;
            pw_thread_loop_signal (g.loop, false);
        };
        e.error   = [] (void* self, uint32_t id, int, int result, const char*)
        {
            auto& g = *static_cast<PipeWireGraph*> (self);
            // Une liaison refusée ne concerne que son objet ; seule la perte du cœur est fatale.
            if (id == PW_ID_CORE && result == -EPIPE)
                g.alive = false;
            pw_thread_loop_signal (g.loop, false);
        };
        return e;
    }();
    pw_core_add_listener (core, &coreHook, &coreEvents, this);

    timer = pw_loop_add_timer (pw_thread_loop_get_loop (loop),
                               [] (void* self, uint64_t) { static_cast<PipeWireGraph*> (self)->updateLinks(); }, this);

    registry = pw_core_get_registry (core, PW_VERSION_REGISTRY, 0);
    static const pw_registry_events registryEvents = []
    {
        pw_registry_events e {};
        e.version = PW_VERSION_REGISTRY_EVENTS;
        e.global  = [] (void* self, uint32_t id, uint32_t, const char* type, uint32_t, const spa_dict* props)
        { static_cast<PipeWireGraph*> (self)->onGlobal (id, type, props); };
        e.global_remove = [] (void* self, uint32_t id) { static_cast<PipeWireGraph*> (self)->onGlobalRemoved (id); };
        return e;
    }();
    pw_registry_add_listener (registry, &registryHook, &registryEvents, this);

    // Entrées virtuelles : des sorties audio aux yeux des applications.
    for (size_t i = 0; i < sinks.size(); ++i)
        sinks[i] = createVirtualNode (kSinkNames[i], kVirtualInputLabels[i], "Audio/Sink");
    // Bus B1..B3 : des micros aux yeux des applications.
    for (size_t i = 0; i < sources.size(); ++i)
        sources[i] = createVirtualNode (kSourceNames[i], kVirtualOutputLabels[i], "Audio/Source/Virtual");

    // Le mixeur : un nœud unique, donc un seul cycle de traitement et aucune latence ajoutée.
    filter = pw_filter_new (core, "Console 1202",
                            pw_properties_new (PW_KEY_NODE_NAME, kFilterName, PW_KEY_NODE_DESCRIPTION, "Console 1202 (mixeur)",
                                               PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Filter", PW_KEY_MEDIA_ROLE, "DSP",
                                               PW_KEY_NODE_LATENCY, kRequestedLatency, PW_KEY_NODE_ALWAYS_PROCESS, "true", nullptr));
    if (filter == nullptr)
    {
        error = "création du mixeur impossible.";
        return false;
    }
    static const pw_filter_events filterEvents = []
    {
        pw_filter_events e {};
        e.version = PW_VERSION_FILTER_EVENTS;
        e.process = [] (void* self, spa_io_position* position) { static_cast<PipeWireGraph*> (self)->process (position); };
        return e;
    }();
    pw_filter_add_listener (filter, &filterHook, &filterEvents, this);

    const auto addPort = [this] (bool input, size_t index)
    {
        return pw_filter_add_port (filter, input ? PW_DIRECTION_INPUT : PW_DIRECTION_OUTPUT, PW_FILTER_PORT_FLAG_MAP_BUFFERS, sizeof (int),
                                   pw_properties_new (PW_KEY_FORMAT_DSP, "32 bit float mono audio",
                                                      PW_KEY_PORT_NAME, filterPortName (input, (int) index).c_str(), nullptr),
                                   nullptr, 0);
    };
    for (size_t i = 0; i < inputPorts.size(); ++i)
        inputPorts[i] = addPort (true, i);
    for (size_t i = 0; i < outputPorts.size(); ++i)
        outputPorts[i] = addPort (false, i);

    if (pw_filter_connect (filter, PW_FILTER_FLAG_RT_PROCESS, nullptr, 0) < 0)
    {
        error = "activation du mixeur refusée.";
        return false;
    }
    return true;
}

pw_proxy* PipeWireGraph::createVirtualNode (const char* name, const char* description, const char* mediaClass)
{
    auto* props = pw_properties_new (PW_KEY_FACTORY_NAME, "support.null-audio-sink", PW_KEY_NODE_NAME, name,
                                     PW_KEY_NODE_DESCRIPTION, description, PW_KEY_MEDIA_CLASS, mediaClass,
                                     PW_KEY_NODE_VIRTUAL, "true", "audio.position", "[ FL FR ]",
                                     "monitor.channel-volumes", "true", nullptr);
    auto* proxy = static_cast<pw_proxy*> (pw_core_create_object (core, "adapter", PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, &props->dict, 0));
    pw_properties_free (props);
    return proxy;
}

void PipeWireGraph::close()
{
    if (loop != nullptr)
        pw_thread_loop_stop (loop);
    alive = false;

    // La boucle est arrêtée : tout peut être détruit depuis ce thread.
    for (auto& [key, proxy] : links)
        pw_proxy_destroy (proxy);
    links.clear();
    if (timer != nullptr)
        pw_loop_destroy_source (pw_thread_loop_get_loop (loop), std::exchange (timer, nullptr));
    if (filter != nullptr)
        pw_filter_destroy (std::exchange (filter, nullptr));
    if (metadata != nullptr)
        pw_proxy_destroy (std::exchange (metadata, nullptr));
    for (auto* group : { sinks.data(), sources.data() })
        for (size_t i = 0; i < 3; ++i)
            if (group[i] != nullptr)
                pw_proxy_destroy (std::exchange (group[i], nullptr));
    if (registry != nullptr)
        pw_proxy_destroy (reinterpret_cast<pw_proxy*> (std::exchange (registry, nullptr)));
    if (core != nullptr)
        pw_core_disconnect (std::exchange (core, nullptr));
    if (context != nullptr)
        pw_context_destroy (std::exchange (context, nullptr));
    if (loop != nullptr)
        pw_thread_loop_destroy (std::exchange (loop, nullptr));
}

// --- Suivi du graphe ------------------------------------------------------------------------
void PipeWireGraph::onGlobal (uint32_t id, const char* type, const spa_dict* props)
{
    const std::string_view kind (type);
    if (kind == PW_TYPE_INTERFACE_Node)
    {
        Node n { lookup (props, PW_KEY_NODE_NAME), lookup (props, PW_KEY_NODE_DESCRIPTION), lookup (props, PW_KEY_MEDIA_CLASS),
                 lookupInt (props, PW_KEY_PRIORITY_SESSION) };
        if (n.description.empty())
            n.description = n.name;
        nodes[id] = std::move (n);
        scheduleLinking();
    }
    else if (kind == PW_TYPE_INTERFACE_Port)
    {
        ports[id] = { (uint32_t) lookupInt (props, PW_KEY_NODE_ID), lookupInt (props, PW_KEY_PORT_ID),
                      lookup (props, PW_KEY_PORT_DIRECTION) == "out", lookup (props, PW_KEY_PORT_NAME) };
        scheduleLinking();
    }
    else if (kind == PW_TYPE_INTERFACE_Metadata && metadata == nullptr && lookup (props, PW_KEY_METADATA_NAME) == "default")
    {
        metadata = static_cast<pw_proxy*> (pw_registry_bind (registry, id, type, PW_VERSION_METADATA, 0));
        static const pw_metadata_events metadataEvents = []
        {
            pw_metadata_events e {};
            e.version  = PW_VERSION_METADATA_EVENTS;
            e.property = [] (void* self, uint32_t subject, const char* key, const char*, const char* value)
            {
                auto& g = *static_cast<PipeWireGraph*> (self);
                if (subject != PW_ID_CORE || key == nullptr)
                    return 0;
                const std::string_view k (key);
                if (k != "default.audio.sink" && k != "default.audio.source")
                    return 0;
                std::string name;
                if (value != nullptr)
                    if (const auto json = nlohmann::json::parse (value, nullptr, false); json.is_object())
                        if (const auto it = json.find ("name"); it != json.end() && it->is_string())
                            name = it->get<std::string>();
                (k == "default.audio.sink" ? g.defaultSink : g.defaultSource) = name;
                g.scheduleLinking();
                return 0;
            };
            return e;
        }();
        pw_metadata_add_listener (reinterpret_cast<struct pw_metadata*> (metadata), &metadataHook, &metadataEvents, this);
    }
}

void PipeWireGraph::onGlobalRemoved (uint32_t id)
{
    if (nodes.erase (id) + ports.erase (id) > 0)
        scheduleLinking();
}

void PipeWireGraph::scheduleLinking()
{
    // Les ports d'un périphérique arrivent un par un : on laisse le graphe se stabiliser 50 ms.
    timespec delay { 0, 50 * SPA_NSEC_PER_MSEC };
    pw_loop_update_timer (pw_thread_loop_get_loop (loop), timer, &delay, nullptr, false);
}

std::vector<uint32_t> PipeWireGraph::portsOf (uint32_t node, bool outputs) const
{
    std::vector<uint32_t> result;
    for (const auto& [id, p] : ports)
        if (p.node == node && p.isOutput == outputs)
            result.push_back (id);
    std::sort (result.begin(), result.end(), [this] (uint32_t a, uint32_t b) { return ports.at (a).index < ports.at (b).index; });
    return result;
}

uint32_t PipeWireGraph::findDevice (const std::string& wantedName, bool automatic, bool input) const
{
    if (wantedName.empty() && ! automatic)
        return SPA_ID_INVALID;

    const auto& systemDefault = input ? defaultSource : defaultSink;
    uint32_t best = SPA_ID_INVALID;
    int bestPriority = -1;
    for (const auto& [id, n] : nodes)
    {
        const bool matches = input ? n.mediaClass.rfind ("Audio/Source", 0) == 0 : n.mediaClass == "Audio/Sink";
        if (! matches || isOwnName (n.name)) // jamais nos propres nœuds : ce serait un larsen numérique
            continue;
        if (n.name == (wantedName.empty() ? systemDefault : wantedName))
            return id;
        if (wantedName.empty() && n.priority > bestPriority)
        {
            best         = id;
            bestPriority = n.priority;
        }
    }
    return best; // périphérique choisi mais absent : aucun, la liaison reviendra avec lui
}

void PipeWireGraph::linkStereo (std::set<LinkKey>& wanted, uint32_t fromNode, uint32_t toNode, const std::array<std::string, 2>& filterPorts, bool filterIsSource)
{
    const auto devicePorts = portsOf (filterIsSource ? toNode : fromNode, ! filterIsSource);
    if (devicePorts.empty())
        return;

    std::array<uint32_t, 2> own { SPA_ID_INVALID, SPA_ID_INVALID };
    for (const auto id : portsOf (filterIsSource ? fromNode : toNode, filterIsSource))
        for (size_t side = 0; side < 2; ++side)
            if (ports.at (id).name == filterPorts[side])
                own[side] = id;

    for (size_t side = 0; side < 2; ++side)
        if (own[side] != SPA_ID_INVALID)
        {
            const auto device = devicePorts[std::min (side, devicePorts.size() - 1)]; // mono : un port pour les deux côtés
            wanted.insert (filterIsSource ? LinkKey { own[side], device } : LinkKey { device, own[side] });
        }
}

void PipeWireGraph::updateLinks()
{
    const auto mixer = pw_filter_get_node_id (filter);
    std::set<LinkKey> wanted;
    if (mixer != SPA_ID_INVALID)
    {
        const auto names = [] (bool input, size_t pair) { return std::array { filterPortName (input, (int) pair * 2), filterPortName (input, (int) pair * 2 + 1) }; };
        for (size_t i = 0; i < kNumHardwareStrips; ++i)
            if (const auto device = findDevice (assignments.inputs[i], i == 0, true); device != SPA_ID_INVALID)
                linkStereo (wanted, device, mixer, names (true, i), false);
        for (size_t i = 0; i < sinks.size(); ++i)
            if (sinks[i] != nullptr)
                linkStereo (wanted, pw_proxy_get_bound_id (sinks[i]), mixer, names (true, kNumHardwareStrips + i), false);
        for (size_t i = 0; i < kNumHardwareBuses; ++i)
            if (const auto device = findDevice (assignments.outputs[i], i == 0, false); device != SPA_ID_INVALID)
                linkStereo (wanted, mixer, device, names (false, i), true);
        for (size_t i = 0; i < sources.size(); ++i)
            if (sources[i] != nullptr)
                linkStereo (wanted, mixer, pw_proxy_get_bound_id (sources[i]), names (false, kNumHardwareBuses + i), true);
    }

    for (auto it = links.begin(); it != links.end();)
        if (! wanted.contains (it->first))
        {
            pw_proxy_destroy (it->second);
            it = links.erase (it);
        }
        else
            ++it;

    for (const auto& key : wanted)
    {
        if (links.contains (key))
            continue;
        const auto text = [] (uint32_t v) { return std::to_string (v); };
        auto* props = pw_properties_new (PW_KEY_LINK_OUTPUT_NODE, text (ports.at (key.first).node).c_str(), PW_KEY_LINK_OUTPUT_PORT, text (key.first).c_str(),
                                         PW_KEY_LINK_INPUT_NODE, text (ports.at (key.second).node).c_str(), PW_KEY_LINK_INPUT_PORT, text (key.second).c_str(), nullptr);
        auto* proxy = static_cast<pw_proxy*> (pw_core_create_object (core, "link-factory", PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0));
        pw_properties_free (props);
        if (proxy != nullptr)
            links[key] = proxy;
    }

    std::vector<AudioDevice> found;
    for (const auto& [id, n] : nodes)
        if (! isOwnName (n.name) && (n.mediaClass == "Audio/Sink" || n.mediaClass.rfind ("Audio/Source", 0) == 0))
            found.push_back ({ n.name, n.description, n.mediaClass != "Audio/Sink" });
    const std::scoped_lock lock (deviceMutex);
    deviceList = std::move (found);
}

std::vector<AudioDevice> PipeWireGraph::devices() const
{
    const std::scoped_lock lock (deviceMutex);
    return deviceList;
}

void PipeWireGraph::setAssignments (const DeviceAssignments& a)
{
    pw_thread_loop_lock (loop);
    assignments = a;
    scheduleLinking();
    pw_thread_loop_unlock (loop);
}

// --- Thread temps réel ----------------------------------------------------------------------
// Les PipeWire anciens (Debian 12) n'annoncent pas leurs décrochages : le compteur y reste à zéro.
template <typename Clock>
std::uint64_t xrunTime (const Clock& clock) noexcept
{
    if constexpr (requires { clock.xrun; })
        return clock.xrun;
    else
        return 0;
}

void PipeWireGraph::process (spa_io_position* position) noexcept
{
    if (position == nullptr || position->clock.rate.denom == 0)
        return;
    const auto n = (uint32_t) position->clock.duration;

    std::array<const float*, RouterMixEngine::kNumInputs> in;
    std::array<float*, RouterMixEngine::kNumOutputs> out;
    for (size_t i = 0; i < in.size(); ++i)
        in[i] = static_cast<const float*> (pw_filter_get_dsp_buffer (inputPorts[i], n));
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<float*> (pw_filter_get_dsp_buffer (outputPorts[i], n));
    mix->process (in.data(), out.data(), (int) n, position->clock.rate.denom);

    if (const auto xrun = xrunTime (position->clock); xrun != lastXrun)
    {
        lastXrun = xrun;
        xrunCount.fetch_add (1, std::memory_order_relaxed);
    }
}
} // namespace

std::unique_ptr<AudioGraph> createPipeWireGraph() { return std::make_unique<PipeWireGraph>(); }
} // namespace c1202::linuxaudio

#pragma GCC diagnostic pop
#endif
