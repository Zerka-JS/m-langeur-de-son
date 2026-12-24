// Hébergement VST3 de bout en bout : analyse, plantages, chargement, audio, état, fenêtres.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "host/HostedPlugin.h"
#include "host/PluginHost.h"
#include "host/PluginWindows.h"
#include "routing/SimulatedBackend.h"

using namespace c1202;

namespace
{
// Laisse tourner la boucle de messages, comme dans l'application.
bool pumpUntil (const std::function<bool()>& condition, int timeoutMs = 20000)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (! condition())
    {
        if (juce::Time::getMillisecondCounter() > end)
            return false;
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
    }
    return true;
}

struct Fixture
{
    juce::File root = juce::File::createTempFile ("console1202-host");
    juce::File plugins = root.getChildFile ("plugins"), data = root.getChildFile ("data");

    Fixture() { plugins.createDirectory(); }
    ~Fixture() { root.deleteRecursively(); }

    juce::File install (const char* source)
    {
        const auto from = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (source));
        const auto to = plugins.getChildFile (from.getFileName());
        REQUIRE (from.exists());
        REQUIRE ((from.isDirectory() ? from.copyDirectoryTo (to) : from.copyFileTo (to)));
        return to;
    }
    void scan (PluginHost& host, int timeoutMs = 3000)
    {
        host.scanner().timeoutMs     = timeoutMs;
        host.scanner().systemFolders = false; // pas les plugins installés sur cette machine
        bool finished = false;
        host.scanner().onProgress = [&] { finished = ! host.scanner().progress().running; };
        host.scanner().scan ({ plugins.getFullPathName() });
        REQUIRE (pumpUntil ([&] { return finished; }));
    }
    static juce::String problemOf (PluginHost& host, const juce::String& name)
    {
        for (const auto& f : host.catalog().blocked())
            if (f.path.contains (name))
                return f.problem;
        return {};
    }
    static const juce::PluginDescription* testPlugin (PluginHost& host)
    {
        static juce::PluginDescription found;
        for (const auto& d : host.catalog().plugins())
            if (d.name == "Console Test")
            {
                found = d;
                return &found;
            }
        return nullptr;
    }
};

juce::String utf8 (const char* text) { return juce::String::fromUTF8 (text); }
} // namespace

TEST_CASE ("analyse : le bon plugin est trouvé, le planteur et le figé sont bloqués, sans dommage")
{
    Fixture f;
    f.install (C1202_TEST_PLUGIN);
    f.install (C1202_CRASHING_PLUGIN);
    const auto hanging = f.install (C1202_HANGING_PLUGIN);
    {
        PluginHost host (f.data);
        f.scan (host);
        REQUIRE (Fixture::testPlugin (host) != nullptr);
        CHECK (Fixture::problemOf (host, "Crashing").contains (utf8 ("planté")));
        CHECK (Fixture::problemOf (host, "Hanging").contains (utf8 ("Ne répond pas")));
    }

    // Au démarrage suivant, tout vient du cache : aucun fichier n'est rouvert.
    PluginHost host (f.data);
    REQUIRE (Fixture::testPlugin (host) != nullptr);
    CHECK (host.catalog().blocked().size() >= 2);
    f.scan (host);
    CHECK (host.scanner().progress().total == 0);

    // Un plugin désinstallé disparaît ; un plugin bloqué peut être réessayé.
    hanging.deleteRecursively();
    host.catalog().unblockAll();
    f.scan (host);
    CHECK (Fixture::problemOf (host, "Hanging").isEmpty());
    CHECK (Fixture::problemOf (host, "Crashing").isNotEmpty());
}

TEST_CASE ("chargement, audio, latence, état et fenêtre")
{
    Fixture f;
    f.install (C1202_TEST_PLUGIN);
    PluginHost host (f.data);
    f.scan (host);
    const auto* description = Fixture::testPlugin (host);
    REQUIRE (description != nullptr);

    auto slot = PluginHost::slotFor (*description);
    std::string error;
    auto effect = host.loadPlugin (slot, error);
    CAPTURE (error);
    REQUIRE (effect != nullptr);
    CHECK_FALSE (f.data.getChildFile ("plugin-en-chargement.txt").existsAsFile());

    constexpr int kBlock = 256;
    Rack rack;
    rack.setEntries ({ { std::make_shared<RackSlot> (effect), false } });
    rack.prepare (48000.0, kBlock);
    CHECK (rack.latencySamples() == 64);
    std::vector<float> l (kBlock), r (kBlock);
    float* stereo[2] { l.data(), r.data() };
    l[0] = 1.0f;
    r[0] = -1.0f;
    rack.process (stereo, kBlock);
    CHECK (l[64] == doctest::Approx (0.5f));
    CHECK (r[64] == doctest::Approx (-0.5f));
    CHECK (l[0] == 0.0f);

    // L'état suit le plugin d'une instance à l'autre.
    auto& plugin = dynamic_cast<HostedPlugin&> (*effect);
    for (auto* p : plugin.instance().getParameters())
        if (p->getName (32) == "Gain")
            p->setValue (0.25f);
    for (int i = 0; i < 4; ++i) // le paramètre passe par le thread audio du plugin
        rack.process (stereo, kBlock);
    slot.pluginState = effect->saveState();
    CHECK_FALSE (slot.pluginState.empty());
    auto second = host.loadPlugin (slot, error);
    REQUIRE (second != nullptr);
    CHECK (second->saveState() == slot.pluginState);

    if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr)
    {
        PluginWindows windows;
        windows.show (*effect, "Test");
        CHECK (windows.isOpen (*effect));
        pumpUntil ([] { return false; }, 200);
        windows.show (*effect, "Test");
        windows.close (*effect);
        CHECK_FALSE (windows.isOpen (*effect));
    }
    else
        MESSAGE ("pas d'écran : fenêtre non testée");
}

TEST_CASE ("une scène venue de l'autre OS retrouve le plugin ; un plugin absent est expliqué")
{
    Fixture f;
    f.install (C1202_TEST_PLUGIN);
    PluginHost host (f.data);
    f.scan (host);
    const auto* description = Fixture::testPlugin (host);
    REQUIRE (description != nullptr);
    std::string error;

    auto slot = PluginHost::slotFor (*description);
    slot.plugin.name = "Ancien nom";
    slot.plugin.windowsPath = "C:\\VST3\\X.vst3";
    slot.plugin.linuxPath = "/nulle/part.vst3";
    CHECK (host.loadPlugin (slot, error) != nullptr); // par l'identifiant
    CHECK (slot.plugin.name == "Console Test");
   #if ! JUCE_WINDOWS
    CHECK (slot.plugin.windowsPath == "C:\\VST3\\X.vst3");
    CHECK (slot.plugin.linuxPath == description->fileOrIdentifier.toStdString());
   #endif

    slot.plugin.uid = "0";
    CHECK (host.loadPlugin (slot, error) != nullptr); // par le nom
    slot.plugin.uid = "0";
    slot.plugin.name = "Inconnu";
    CHECK (host.loadPlugin (slot, error) == nullptr);
    CHECK (error.find ("Introuvable") != std::string::npos);

    slot = PluginHost::slotFor (*description);
    host.setLoadingEnabled (false);
    CHECK (host.loadPlugin (slot, error) == nullptr);
}

TEST_CASE ("un plugin qui a fait tomber l'application au chargement est bloqué au démarrage suivant")
{
    Fixture f;
    const auto file = f.install (C1202_TEST_PLUGIN);
    {
        PluginHost host (f.data);
        f.scan (host);
        REQUIRE (Fixture::testPlugin (host) != nullptr);
    }
    f.data.getChildFile ("plugin-en-chargement.txt").replaceWithText ("VST3\n" + file.getFullPathName() + "\n");
    PluginHost host (f.data);
    CHECK (Fixture::testPlugin (host) == nullptr);
    CHECK (host.catalog().blocked().size() == 1);
}

TEST_CASE ("dans la console complète : le plugin traite le master et son état part dans la scène")
{
    Fixture f;
    f.install (C1202_TEST_PLUGIN);
    PluginHost host (f.data);
    f.scan (host);
    const auto* description = Fixture::testPlugin (host);
    REQUIRE (description != nullptr);

    SimulatedBackend backend;
    ConsoleController console (backend, host);
    constexpr RackId master { RackId::Kind::master, 0 };
    console.addSlot (master, PluginHost::slotFor (*description));
    console.start();
    REQUIRE (pumpUntil ([&] { console.pump(); return console.slots (master)[0].latencySamples == 64 && console.engine().sampleRate() > 0; }));
    CHECK (pumpUntil ([&] { console.pump(); return console.levels().buses[A1].left > 0.0f; }));
    CHECK (console.slots (master)[0].problem.empty());
    CHECK_FALSE (console.captureScene().master.insert.slots[0].pluginState.empty());
    console.stop();
}

TEST_CASE ("scène ouverte avant l'analyse : le plugin arrive ensuite, sauf si la protection après plantage est active")
{
    Fixture f;
    f.install (C1202_TEST_PLUGIN);
    SlotState slot;
    slot.kind = SlotState::Kind::plugin;
    slot.plugin.format = "VST3";
    slot.plugin.name = "Console Test";
    slot.plugin.manufacturer = "Console 1202";
    auto scene = ConsoleState::makeDefault();
    scene.master.insert.slots = { slot };

    PluginHost host (f.data);
    SimulatedBackend backend;
    ConsoleController console (backend, host);
    constexpr RackId master { RackId::Kind::master, 0 };
    host.setLoadingEnabled (false);
    console.loadScene (scene, true);
    f.scan (host);
    REQUIRE (Fixture::testPlugin (host) != nullptr);
    console.loadMissingPlugins();
    CHECK (console.slots (master)[0].effect == nullptr);

    host.setLoadingEnabled (true);
    console.loadMissingPlugins();
    CHECK (console.slots (master)[0].effect != nullptr);
    CHECK (console.slots (master)[0].problem.empty());
}

int main (int argc, char** argv)
{
    // Ce même exécutable sert d'analyseur, comme l'application.
    juce::StringArray arguments;
    for (int i = 1; i < argc; ++i)
        arguments.add (juce::String::fromUTF8 (argv[i]));
    if (const auto exitCode = PluginScanner::runChildIfRequested (arguments))
        return *exitCode;

    const juce::ScopedJuceInitialiser_GUI juceRuntime;
    doctest::Context context (argc, argv);
    return context.run();
}
