// Tests sur de VRAIS serveurs audio (PipeWire + WirePlumber, puis JACK en mode « dummy »), lancés
// dans un environnement privé : la session audio de l'utilisateur n'est jamais touchée.
//
// À lancer par CTest, ou à la main :  dbus-run-session -- ./console1202_linux_audio_tests
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "AudioHelpers.h"
#include "control/ConsoleController.h"
#include "control/DjController.h"
#include "control/StudioController.h"
#include "routing/linux/PipeWireJackBackend.h"

#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>

extern char** environ;

using namespace c1202;
using namespace std::chrono_literals;
using test::waitUntil;
namespace fs = std::filesystem;

namespace
{
// Processus enfant, arrêté avec l'objet.
class Child
{
public:
    explicit Child (std::vector<std::string> command)
    {
        std::vector<char*> argv;
        for (auto& c : command)
            argv.push_back (c.data());
        argv.push_back (nullptr);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init (&actions);
        if (std::getenv ("C1202_TEST_VERBOSE") == nullptr)
            for (const int fd : { 1, 2 })
                posix_spawn_file_actions_addopen (&actions, fd, "/dev/null", O_WRONLY, 0);
        if (posix_spawnp (&pid, argv[0], &actions, nullptr, argv.data(), environ) != 0)
            pid = -1;
        posix_spawn_file_actions_destroy (&actions);
    }
    ~Child() { stop(); }
    Child (const Child&) = delete;
    Child& operator= (const Child&) = delete;

    void stop (int signal = SIGTERM)
    {
        if (pid > 0)
        {
            kill (pid, signal);
            waitpid (pid, nullptr, 0);
        }
        pid = -1;
    }
    int wait()
    {
        int status = -1;
        if (pid > 0)
            waitpid (pid, &status, 0);
        pid = -1;
        return WIFEXITED (status) ? WEXITSTATUS (status) : -1;
    }

private:
    pid_t pid = -1;
};

bool commandExists (const std::string& name) { return std::system (("command -v " + name + " >/dev/null 2>&1").c_str()) == 0; }

struct NoPlugins final : IPluginLoader
{
    std::shared_ptr<IRackEffect> loadPlugin (SlotState&, std::string&) override { return nullptr; }
};

// PipeWire, WirePlumber, et une carte son factice : des haut-parleurs et un micro.
struct PipeWireServer
{
    std::unique_ptr<Child> daemon, session, speakers, mic;

    void start()
    {
        daemon = std::make_unique<Child> (std::vector<std::string> { "pipewire" });
        REQUIRE (waitUntil ([] { return fs::exists (fs::path (std::getenv ("XDG_RUNTIME_DIR")) / "pipewire-0"); }));
        session  = std::make_unique<Child> (std::vector<std::string> { "wireplumber" });
        speakers = node ("fake.speakers", "Audio/Sink");
        mic      = node ("fake.mic", "Audio/Source/Virtual");
    }
    void kill()
    {
        for (auto* c : { &mic, &speakers, &session, &daemon })
            c->reset();
        fs::remove (fs::path (std::getenv ("XDG_RUNTIME_DIR")) / "pipewire-0");
    }

private:
    static std::unique_ptr<Child> node (const std::string& name, const std::string& mediaClass)
    {
        // object.linger : le nœud survit à pw-cli, comme une vraie carte son.
        return std::make_unique<Child> (std::vector<std::string> { "pw-cli", "create-node", "adapter",
            "{ factory.name=support.null-audio-sink node.name=" + name + " media.class=" + mediaClass
                + " audio.position=[ FL FR ] object.linger=true }" });
    }
};

void writeSine (const fs::path& path, float amplitude, int seconds)
{
    constexpr std::uint32_t rate = 48000;
    const auto frames = rate * (std::uint32_t) seconds;
    std::ofstream f (path, std::ios::binary);
    const auto put32 = [&f] (std::uint32_t v) { f.write (reinterpret_cast<const char*> (&v), 4); };
    const auto put16 = [&f] (std::uint16_t v) { f.write (reinterpret_cast<const char*> (&v), 2); };
    f << "RIFF"; put32 (36 + frames * 4); f << "WAVEfmt "; put32 (16); put16 (1); put16 (2); put32 (rate); put32 (rate * 4); put16 (4); put16 (16);
    f << "data"; put32 (frames * 4);
    for (std::uint32_t i = 0; i < frames; ++i)
    {
        const auto s = (std::int16_t) (amplitude * 32767.0 * std::sin (2.0 * 3.141592653589793 * 997.0 * i / rate));
        put16 ((std::uint16_t) s); put16 ((std::uint16_t) s);
    }
}

// Crête d'un WAV PCM 16 bits, hors 0,3 s de début.
float wavPeak (const fs::path& path)
{
    std::ifstream f (path, std::ios::binary);
    std::vector<char> bytes ((std::istreambuf_iterator<char> (f)), {});
    float peak = 0.0f;
    for (size_t i = 44 + 57600; i + 1 < bytes.size(); i += 2)
    {
        std::int16_t s = 0;
        std::memcpy (&s, &bytes[i], 2);
        peak = std::max (peak, std::abs ((float) s / 32768.0f));
    }
    return peak;
}

struct App
{
    PipeWireJackBackend backend;
    NoPlugins plugins;
    ConsoleController console { backend, plugins };

    bool waitRunning (std::chrono::milliseconds timeout = 10s)
    {
        return waitUntil ([this] { console.pump(); return backend.status().state == RouterState::running && console.engine().sampleRate() > 0; }, timeout);
    }
    // Crêtes observées pendant une durée.
    RouterLevels listen (std::chrono::milliseconds duration)
    {
        RouterLevels peak;
        console.pump();
        for (const auto end = std::chrono::steady_clock::now() + duration; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for (20ms))
        {
            console.pump();
            for (size_t i = 0; i < 8; ++i)
            {
                peak.strips[i].left = std::max (peak.strips[i].left, console.levels().strips[i].left);
                peak.buses[i].left  = std::max (peak.buses[i].left, console.levels().buses[i].left);
            }
        }
        return peak;
    }
};

fs::path scratch;
} // namespace

TEST_CASE ("PipeWire : sans serveur, l'état est clair, puis la connexion se fait seule" * doctest::skip (! commandExists ("wireplumber")))
{
    PipeWireServer server;
    App app;
    app.console.start();
    REQUIRE (waitUntil ([&] { return app.backend.status().state == RouterState::engineNotRunning; }));
    CHECK_FALSE (app.backend.diagnose().empty());

    server.start();
    REQUIRE (app.waitRunning());
    CHECK (app.backend.status().engineName == "PipeWire");
    CHECK (app.backend.status().sampleRate == 48000.0);
    CHECK (app.backend.capabilities().providesVirtualDevices);
    REQUIRE (waitUntil ([&] { return app.backend.devices().size() == 2; }));

    const auto wav = scratch / "sine.wav", recorded = scratch / "b1.wav";
    writeSine (wav, 0.5f, 6);

    // --- Une application joue dans l'entrée virtuelle VAIO : voie 7/8, routée vers A1 et B1 ---
    {
        Child player ({ "pw-cat", "--playback", "--target", "console1202.vaio", wav });
        REQUIRE (waitUntil ([&] { app.console.pump(); return app.console.levels().strips[5].left > 0.4f; }));
        {
            // --- Et une autre enregistre depuis le micro virtuel B1 ---
            Child recorder ({ "pw-cat", "--record", "--target", "console1202.b1", "--format", "s16", recorded });
            const auto levels = app.listen (1200ms);
            recorder.stop (SIGINT);
            CHECK (levels.strips[5].left == doctest::Approx (0.5f).epsilon (0.03));
            CHECK (levels.buses[A1].left == doctest::Approx (0.5f).epsilon (0.03));
            CHECK (levels.strips[0].left == 0.0f);
        }
        CHECK (wavPeak (recorded) == doctest::Approx (0.5f).epsilon (0.03));

        // --- Fader à -12 dB et route B1 retirée ---
        app.console.edit ([] (ConsoleState& s) { s.channels[6].faderDb = -12.0412f; s.channels[6].routes[B1] = false; });
        app.listen (100ms);
        const auto lower = app.listen (400ms);
        CHECK (lower.buses[A1].left == doctest::Approx (0.125f).epsilon (0.03));
        CHECK (lower.buses[B1].left < 0.001f);
    }

    // --- A1 arrive bien jusqu'aux haut-parleurs : enregistrement de leur moniteur ---
    {
        app.console.edit ([] (ConsoleState& s) { s.channels[6].faderDb = 0.0f; });
        Child player ({ "pw-cat", "--playback", "--target", "console1202.vaio", wav });
        const auto speakers = scratch / "speakers.wav";
        Child recorder ({ "pw-cat", "--record", "--target", "fake.speakers", "-P", "stream.capture.sink=true", "--format", "s16", speakers });
        app.listen (1500ms);
        recorder.stop (SIGINT);
        CHECK (wavPeak (speakers) == doctest::Approx (0.5f).epsilon (0.03));
    }

    // --- Le serveur meurt puis revient : tout se rétablit sans intervention ---
    const auto connections = app.backend.connectionCount();
    server.kill();
    REQUIRE (waitUntil ([&] { return ! app.backend.status().isConnected(); }));
    server.start();
    REQUIRE (app.waitRunning (15s));
    CHECK (app.backend.connectionCount() == connections + 1);
    CHECK (app.backend.params().strips[5].routes[A1]);
    {
        Child player ({ "pw-cat", "--playback", "--target", "console1202.vaio", wav });
        CHECK (waitUntil ([&] { app.console.pump(); return app.console.levels().buses[A1].left > 0.4f; }));
    }

    // --- En quittant, aucun périphérique virtuel ne reste derrière nous ---
    CHECK (std::system ("pw-cli ls Node | grep -q console1202") == 0);
    app.console.stop();
    std::this_thread::sleep_for (200ms);
    CHECK (std::system ("pw-cli ls Node | grep -q console1202") != 0);
}

TEST_CASE ("PipeWire : les platines et le studio sortent des haut-parleurs, et une prise s'enregistre" * doctest::skip (! commandExists ("wireplumber")))
{
    const auto tone = [] (float amplitude, double frequency)
    {
        auto audio = std::make_shared<AudioData>();
        audio->sampleRate = 48000.0;
        for (int i = 0; i < 48000 * 20; ++i)
            audio->channels[0].push_back (amplitude * (float) std::sin (2.0 * 3.141592653589793 * frequency * i / 48000.0));
        return audio;
    };
    test::FakeFiles disk;
    disk.files["platine"] = tone (0.4f, 997.0);
    disk.files["piste"]   = tone (0.2f, 440.0);

    // Même ordre que dans l'application : les invités vivent plus longtemps que l'audio.
    DjEngine djEngine;
    StudioEngine studioEngine;
    PipeWireServer server;
    server.start();
    App app;
    app.console.engine().addGuest (djEngine);
    app.console.engine().addGuest (studioEngine);
    MediaPool media (disk.decoder());
    DjController dj (djEngine, media);
    StudioController studio (studioEngine, app.console.engine(), media, (scratch / "prises").string());
    app.console.start();
    REQUIRE (app.waitRunning());
    const auto pump = [&] { app.console.pump(); dj.pump(); studio.pump(); };
    const auto listen = [&] (std::chrono::milliseconds duration)
    {
        for (const auto end = std::chrono::steady_clock::now() + duration; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for (10ms))
            pump();
    };
    const auto speakers = [&] (const char* name)
    {
        const auto file = scratch / name;
        Child recorder ({ "pw-cat", "--record", "--target", "fake.speakers", "-P", "stream.capture.sink=true", "--format", "s16", file });
        listen (1300ms);
        recorder.stop (SIGINT);
        return wavPeak (file);
    };

    // --- Platine A, par la voie 9/10 ---
    REQUIRE (dj.load (0, "platine"));
    REQUIRE (waitUntil ([&] { pump(); return dj.deck (0).isLoaded(); }));
    dj.edit (0, [] (DjDeck& d) { d.trimDb = 0.0f; }); // sans l'égalisation automatique des volumes
    dj.togglePlay (0);
    listen (200ms);
    CHECK (speakers ("platine.wav") == doctest::Approx (0.4f).epsilon (0.03));

    // --- Le studio enregistre cette voie pendant qu'elle joue ---
    studio.edit ("Piste", [] (StudioProject& p)
    {
        auto* t  = p.addTrack ("Prise");
        t->input = { RecordSource::Kind::channel, 7 };
        t->armed = true;
    });
    std::string error;
    REQUIRE_MESSAGE (studio.startRecording (error), error);
    listen (1000ms);
    studio.stop();
    REQUIRE (waitUntil ([&] { pump(); return ! studio.isRecording() && ! studio.project().tracks[0].clips.empty(); }));
    const auto take = studio.project().tracks[0].clips[0];
    CHECK (take.length == doctest::Approx (1.0).epsilon (0.2));
    const auto audio = test::readWav (take.path);
    float peak = 0.0f;
    for (const float x : audio.channels[0])
        peak = std::max (peak, std::abs (x));
    CHECK (peak == doctest::Approx (0.4f).epsilon (0.03));
    dj.stopAll();

    // --- Une piste du studio, par le retour USB ---
    StudioProject project;
    const auto track = project.addTrack ("Piste")->id;
    StudioClip clip;
    clip.path   = "piste";
    clip.length = 20.0;
    project.addClip (track, clip);
    studio.open (project);
    REQUIRE (waitUntil ([&] { pump(); return studio.media ("piste") != nullptr && studio.media ("piste")->isReady(); }));
    studio.play();
    listen (200ms);
    CHECK (speakers ("piste.wav") == doctest::Approx (0.2f).epsilon (0.03));

    // --- COUPER TOUT : silence, mais la lecture avance ; puis tout revient ---
    app.console.setPanic (true);
    listen (200ms);
    CHECK (speakers ("coupe.wav") < 0.001f);
    CHECK (studio.isPlaying());
    app.console.setPanic (false);
    listen (200ms);
    CHECK (speakers ("retour.wav") == doctest::Approx (0.2f).epsilon (0.03));

    app.console.stop();
    studio.shutdown();
}

TEST_CASE ("JACK : repli quand PipeWire est absent" * doctest::skip (! commandExists ("jackd")))
{
    fs::remove (fs::path (std::getenv ("XDG_RUNTIME_DIR")) / "pipewire-0");
    const std::vector<std::string> command { "jackd", "--no-realtime", "-d", "dummy", "-r", "44100", "-p", "256" };
    auto server = std::make_unique<Child> (command);
    App app;
    app.console.start();
    REQUIRE (app.waitRunning());
    CHECK (app.backend.status().engineName == "JACK");
    CHECK (app.backend.status().sampleRate == 44100.0);
    CHECK (app.backend.status().blockSize == 256);
    CHECK_FALSE (app.backend.capabilities().providesVirtualDevices);
    CHECK (app.backend.devices().size() == 2);
    CHECK (std::system ("jack_lsp -c 2>/dev/null | grep -A1 system:playback_1 | grep -q Console1202:A1_L") == 0);

    server.reset();
    REQUIRE (waitUntil ([&] { return ! app.backend.status().isConnected(); }));
    server = std::make_unique<Child> (command);
    CHECK (app.waitRunning (15s));
    app.console.stop();
}

int main (int argc, char** argv)
{
    // Environnement privé : socket, configuration et état à part de ceux de l'utilisateur.
    auto pattern = (fs::temp_directory_path() / "console1202-audio-XXXXXX").string();
    scratch = mkdtemp (pattern.data());
    fs::permissions (scratch, fs::perms::owner_all);
    for (const auto* name : { "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_STATE_HOME" })
        setenv (name, scratch.c_str(), 1);

    // Sans systemd-logind (conteneur, CI), le module Bluetooth de WirePlumber l'arrête au démarrage.
    const auto writeConfig = [] (const char* path, const char* text)
    {
        const auto file = scratch / "wireplumber" / path;
        fs::create_directories (file.parent_path());
        std::ofstream (file) << text;
    };
    writeConfig ("bluetooth.lua.d/51-test.lua", "bluez_monitor.enabled = false\nbluez_monitor.properties[\"with-logind\"] = false\n");  // 0.4
    writeConfig ("wireplumber.conf.d/51-test.conf", "wireplumber.profiles = { main = { hardware.bluetooth = disabled } }\n"); // 0.5

    setenv ("JACK_DEFAULT_SERVER", ("console1202-" + std::to_string (getpid())).c_str(), 1);

    doctest::Context context (argc, argv);
    const int result = context.run();
    fs::remove_all (scratch);
    return result;
}
