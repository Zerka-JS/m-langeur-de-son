// Repli JACK. libjack est chargée à l'exécution : elle n'est requise ni pour compiler ni pour lancer
// l'application. Seules les fonctions de base de l'API (stables depuis JACK 1) sont utilisées.
#include "AudioGraph.h"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <dlfcn.h>
#include <mutex>

namespace c1202::linuxaudio
{
namespace
{
struct jack_client_t;
struct jack_port_t;
using Frames = std::uint32_t;

constexpr const char* kAudioType = "32 bit float mono audio";
constexpr int kNoStartServer = 0x01;
enum PortFlags : unsigned long { portIsInput = 1, portIsOutput = 2, portIsPhysical = 4 };

struct JackApi
{
    jack_client_t* (*client_open) (const char*, int options, int* status, ...) = nullptr;
    int (*client_close) (jack_client_t*) = nullptr;
    char* (*get_client_name) (jack_client_t*) = nullptr;
    int (*activate) (jack_client_t*) = nullptr;
    Frames (*get_sample_rate) (jack_client_t*) = nullptr;
    int (*set_process_callback) (jack_client_t*, int (*) (Frames, void*), void*) = nullptr;
    int (*set_xrun_callback) (jack_client_t*, int (*) (void*), void*) = nullptr;
    void (*on_shutdown) (jack_client_t*, void (*) (void*), void*) = nullptr;
    jack_port_t* (*port_register) (jack_client_t*, const char*, const char*, unsigned long flags, unsigned long size) = nullptr;
    void* (*port_get_buffer) (jack_port_t*, Frames) = nullptr;
    const char** (*get_ports) (jack_client_t*, const char*, const char*, unsigned long) = nullptr;
    int (*connect) (jack_client_t*, const char*, const char*) = nullptr;
    int (*disconnect) (jack_client_t*, const char*, const char*) = nullptr;
    void (*free) (void*) = nullptr;
    const char* (*get_version_string)() = nullptr; // absente de certaines versions

    static const JackApi* load()
    {
        static const JackApi api = []
        {
            JackApi a;
            auto* library = dlopen ("libjack.so.0", RTLD_NOW | RTLD_LOCAL);
            if (library == nullptr)
                return a;
            const auto bind = [library] (auto& f, const char* name) { f = reinterpret_cast<std::remove_reference_t<decltype (f)>> (dlsym (library, name)); return f != nullptr; };
            const bool ok = bind (a.client_close, "jack_client_close") && bind (a.get_client_name, "jack_get_client_name")
                && bind (a.activate, "jack_activate") && bind (a.get_sample_rate, "jack_get_sample_rate")
                && bind (a.set_process_callback, "jack_set_process_callback") && bind (a.set_xrun_callback, "jack_set_xrun_callback")
                && bind (a.on_shutdown, "jack_on_shutdown") && bind (a.port_register, "jack_port_register")
                && bind (a.port_get_buffer, "jack_port_get_buffer") && bind (a.get_ports, "jack_get_ports")
                && bind (a.connect, "jack_connect") && bind (a.disconnect, "jack_disconnect") && bind (a.free, "jack_free");
            bind (a.get_version_string, "jack_get_version_string");
            if (ok)
                bind (a.client_open, "jack_client_open"); // renseignée en dernier : sert de témoin
            return a;
        }();
        return api.client_open != nullptr ? &api : nullptr;
    }
};

class JackGraph final : public AudioGraph
{
public:
    explicit JackGraph (const JackApi& a) : jack (a) {}

    ~JackGraph() override
    {
        if (client != nullptr)
            jack.client_close (client);
    }

    bool open (RouterMixEngine& engine, std::string& error) override
    {
        mix = &engine;
        // Ne lance pas de serveur : prendre la carte son en exclusivité doit rester une décision de l'utilisateur.
        client = jack.client_open ("Console1202", kNoStartServer, nullptr);
        if (client == nullptr)
        {
            error = "aucun serveur en marche.";
            return false;
        }
        rate = jack.get_sample_rate (client);
        jack.set_process_callback (client, [] (Frames n, void* self) { return static_cast<JackGraph*> (self)->process (n); }, this);
        jack.set_xrun_callback (client, [] (void* self) { static_cast<JackGraph*> (self)->xrunCount.fetch_add (1); return 0; }, this);
        jack.on_shutdown (client, [] (void* self) { static_cast<JackGraph*> (self)->alive.store (false); }, this);

        for (size_t i = 0; i < inputPorts.size(); ++i)
            inputPorts[i] = jack.port_register (client, portName (true, i).c_str(), kAudioType, portIsInput, 0);
        for (size_t i = 0; i < outputPorts.size(); ++i)
            outputPorts[i] = jack.port_register (client, portName (false, i).c_str(), kAudioType, portIsOutput, 0);
        if (std::count (inputPorts.begin(), inputPorts.end(), nullptr) + std::count (outputPorts.begin(), outputPorts.end(), nullptr) > 0)
        {
            error = "création des ports refusée.";
            return false;
        }
        alive.store (true);
        if (jack.activate (client) != 0)
        {
            error = "activation refusée.";
            return false;
        }
        return true;
    }

    bool isAlive() const override { return alive.load(); }
    std::string engineName() const override { return "JACK"; }
    std::string engineVersion() const override { return jack.get_version_string != nullptr ? jack.get_version_string() : ""; }
    bool providesVirtualDevices() const override { return false; }
    std::uint32_t xruns() const override { return xrunCount.load(); }

    // Ports physiques regroupés par paires : « system:capture_1|system:capture_2 ».
    std::vector<AudioDevice> devices() const override
    {
        std::vector<AudioDevice> result;
        for (const bool input : { true, false })
        {
            const auto names = physicalPorts (input);
            for (size_t i = 0; i < names.size(); i += 2)
            {
                const bool pair = i + 1 < names.size();
                result.push_back ({ pair ? names[i] + "|" + names[i + 1] : names[i], pair ? names[i] + " + " + names[i + 1] : names[i], input });
            }
        }
        return result;
    }

    void setAssignments (const DeviceAssignments& a) override
    {
        for (const auto& [from, to] : connections)
            jack.disconnect (client, from.c_str(), to.c_str());
        connections.clear();

        const std::string own = std::string (jack.get_client_name (client)) + ":";
        const auto link = [&] (std::string device, bool input, size_t pair)
        {
            if (device.empty() && pair == 0) // entrée 1 et A1 : première paire physique
                for (const auto& d : devices())
                    if (d.isInput == input) { device = d.id; break; }
            if (device.empty())
                return;
            const auto split = device.find ('|');
            const std::array<std::string, 2> sides { device.substr (0, split), split == std::string::npos ? device : device.substr (split + 1) };
            for (size_t side = 0; side < 2; ++side)
            {
                const auto mine = own + portName (input, pair * 2 + side);
                auto connection = input ? std::pair (sides[side], mine) : std::pair (mine, sides[side]);
                if (jack.connect (client, connection.first.c_str(), connection.second.c_str()) == 0)
                    connections.push_back (std::move (connection));
            }
        };
        for (size_t i = 0; i < a.inputs.size(); ++i)
            link (a.inputs[i], true, i);
        for (size_t i = 0; i < a.outputs.size(); ++i)
            link (a.outputs[i], false, i);
    }

private:
    static std::string portName (bool input, size_t index)
    {
        const std::string side = index % 2 == 0 ? "_L" : "_R";
        const auto pair = index / 2;
        if (! input)
            return kBusNames[pair] + side;
        constexpr std::array<const char*, kNumVirtualStrips> virtualNames { "VAIO", "AUX", "VAIO3" };
        return (pair < kNumHardwareStrips ? "strip" + std::to_string (pair + 1) : std::string (virtualNames[pair - kNumHardwareStrips])) + side;
    }

    std::vector<std::string> physicalPorts (bool input) const
    {
        std::vector<std::string> names;
        // Un port physique d'ENTRÉE du système est une SORTIE du point de vue de JACK.
        if (auto** list = jack.get_ports (client, nullptr, kAudioType, portIsPhysical | (input ? portIsOutput : portIsInput)))
        {
            for (auto** p = list; *p != nullptr; ++p)
                names.emplace_back (*p);
            jack.free (list);
        }
        return names;
    }

    int process (Frames n) noexcept
    {
        std::array<const float*, RouterMixEngine::kNumInputs> in;
        std::array<float*, RouterMixEngine::kNumOutputs> out;
        for (size_t i = 0; i < in.size(); ++i)
            in[i] = static_cast<const float*> (jack.port_get_buffer (inputPorts[i], n));
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = static_cast<float*> (jack.port_get_buffer (outputPorts[i], n));
        mix->process (in.data(), out.data(), (int) n, rate);
        return 0;
    }

    const JackApi& jack;
    RouterMixEngine* mix = nullptr;
    jack_client_t* client = nullptr;
    double rate = 48000.0;
    std::array<jack_port_t*, RouterMixEngine::kNumInputs> inputPorts {};
    std::array<jack_port_t*, RouterMixEngine::kNumOutputs> outputPorts {};
    std::vector<std::pair<std::string, std::string>> connections;
    std::atomic<bool> alive { false };
    std::atomic<std::uint32_t> xrunCount { 0 };
};
} // namespace

std::unique_ptr<AudioGraph> createJackGraph()
{
    const auto* api = JackApi::load();
    return api != nullptr ? std::make_unique<JackGraph> (*api) : nullptr;
}
} // namespace c1202::linuxaudio
