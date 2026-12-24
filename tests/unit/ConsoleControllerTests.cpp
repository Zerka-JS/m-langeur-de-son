#include "FakeVoicemeeter.h"
#include "TestHelpers.h"
#include "control/ConsoleController.h"
#include "core/model/SceneSerializer.h"
#include "routing/SimulatedBackend.h"
#include "routing/voicemeeter/VoicemeeterBackend.h"

#include <doctest/doctest.h>

#include <set>

using namespace c1202;
using test::FakeEffect;
using test::waitUntil;

TEST_SUITE_BEGIN ("controller");

namespace
{
struct Loader final : IPluginLoader
{
    std::shared_ptr<IRackEffect> loadPlugin (SlotState& s, std::string& error) override
    {
        ++attempts;
        if (known.contains (s.plugin.name))
        {
            loadedState = s.pluginState;
            return std::make_shared<FakeEffect> (1.0f, 10);
        }
        error = "Plugin introuvable sur cette machine.";
        return nullptr;
    }
    std::set<std::string> known { "Présent" };
    std::string loadedState;
    int attempts = 0;
};

SlotState plugin (const char* name)
{
    SlotState s;
    s.kind = SlotState::Kind::plugin;
    s.plugin.name = name;
    s.pluginState = "original";
    return s;
}

constexpr RackId kMaster { RackId::Kind::master, 0 };
constexpr RackId kFx1 { RackId::Kind::fx, 0 };
} // namespace

TEST_CASE ("moteur interne : la console impose ses réglages")
{
    SimulatedBackend backend;
    Loader loader;
    ConsoleController c (backend, loader);
    CHECK (backend.params().strips[0].routes == c.state().channels[0].routes);
    c.edit ([] (ConsoleState& s) { s.channels[6].faderDb = -9.0f; s.channels[6].mute = true; s.buses[A1].gainDb = -3.0f; });
    CHECK (backend.params().strips[5].gainDb == -9.0f); // voie 7/8 = strip 6
    CHECK (backend.params().strips[5].mute);
    CHECK (backend.params().buses[A1].gainDb == -3.0f);

    c.start();
    CHECK (waitUntil ([&] { c.pump(); return c.engine().sampleRate() == 48000.0 && c.levels().buses[A1].left > 0.0f; }));
    c.stop();
}

TEST_CASE ("Voicemeeter : la console adopte ses réglages, puis tout reste synchronisé")
{
    test::FakeVoicemeeter vm;
    vm.parameters["Strip[0].Gain"].value = -18.0f;
    vm.parameters["Strip[0].B3"].value = 1.0f;
    vm.launch();
    VoicemeeterBackend backend (vm.loader());
    Loader loader;
    ConsoleController c (backend, loader);
    c.start();
    REQUIRE (waitUntil ([&] { c.pump(); return c.state().channels[0].faderDb == -18.0f; }));
    CHECK (c.state().channels[0].routes[B3]);
    CHECK (vm.writeCount ("Strip[0].Gain") == 0); // la connexion seule ne modifie rien

    c.edit ([] (ConsoleState& s) { s.channels[0].faderDb = -2.0f; });
    CHECK (waitUntil ([&] { c.pump(); return vm.value ("Strip[0].Gain") == -2.0f; }));
    vm.userChanges ("Strip[5].Mute", 1.0f);
    CHECK (waitUntil ([&] { c.pump(); return c.state().channels[6].mute; }));
    CHECK (c.state().channels[0].faderDb == -2.0f);

    // Une scène ouverte par l'utilisateur s'applique à Voicemeeter.
    auto scene = ConsoleState::makeDefault();
    scene.channels[1].faderDb = -7.0f;
    c.loadScene (scene);
    CHECK (waitUntil ([&] { c.pump(); return vm.value ("Strip[1].Gain") == -7.0f && vm.value ("Strip[5].Mute") == 0.0f; }));
}

TEST_CASE ("Voicemeeter : un strip non affecté n'est jamais modifié")
{
    test::FakeVoicemeeter vm;
    vm.launch();
    VoicemeeterBackend backend (vm.loader());
    Loader loader;
    ConsoleController c (backend, loader);
    c.start();
    REQUIRE (waitUntil ([&] { c.pump(); return c.status().isConnected(); }));
    c.pump();
    c.edit ([] (ConsoleState& s) { s.channels[2].strip = kUnassigned; s.channels[2].faderDb = -50.0f; s.channels[3].faderDb = -4.0f; });
    REQUIRE (waitUntil ([&] { return vm.value ("Strip[3].Gain") == -4.0f; }));
    CHECK (vm.writeCount ("Strip[2].Gain") == 0);
}

TEST_CASE ("une scène ouverte hors connexion s'applique à la connexion ; la reprise de session, non")
{
    for (const bool sessionRestore : { false, true })
    {
        CAPTURE (sessionRestore);
        test::FakeVoicemeeter vm;
        vm.parameters["Strip[0].Gain"].value = -18.0f;
        VoicemeeterBackend backend (vm.loader());
        Loader loader;
        ConsoleController c (backend, loader);
        c.start();
        auto scene = ConsoleState::makeDefault();
        scene.channels[0].faderDb = -5.0f;
        c.loadScene (scene, sessionRestore);
        vm.launch();
        REQUIRE (waitUntil ([&] { c.pump(); return c.status().isConnected(); }));
        CHECK (waitUntil ([&] { c.pump(); return vm.value ("Strip[0].Gain") == (sessionRestore ? -18.0f : -5.0f)
                                              && c.state().channels[0].faderDb == vm.value ("Strip[0].Gain"); }));
    }
}

TEST_CASE ("racks : ajout, déplacement, retrait, et fermeture des fenêtres")
{
    SimulatedBackend backend;
    Loader loader;
    ConsoleController c (backend, loader);
    int closed = 0;
    c.onEffectAboutToClose = [&] (IRackEffect&) { ++closed; };

    c.addSlot (kMaster, plugin ("Présent"));
    CHECK (loader.loadedState == "original");
    c.addSlot (kMaster, SlotState {});
    const auto before = c.slots (kMaster);
    REQUIRE (before.size() == 2);
    c.moveSlot (kMaster, 0, 1);
    CHECK (c.slots (kMaster)[1].id == before[0].id);
    CHECK (c.rackState (kMaster).slots[1].plugin.name == "Présent");
    c.removeSlot (kMaster, 1);
    CHECK (closed == 1);
    CHECK (c.slots (kMaster).size() == 1);
}

TEST_CASE ("un effet passe d'une colonne à l'autre sans être rechargé")
{
    SimulatedBackend backend;
    Loader loader;
    ConsoleController c (backend, loader);
    int closed = 0;
    c.onEffectAboutToClose = [&] (IRackEffect&) { ++closed; };
    constexpr RackId voice { RackId::Kind::channelPre, 0 }, afterFader { RackId::Kind::channelPost, 0 }, usb { RackId::Kind::usbReturn, 0 };
    c.addSlot (voice, plugin ("Présent"));
    c.addSlot (voice, SlotState {});
    c.start();
    REQUIRE (waitUntil ([&] { c.pump(); return c.engine().sampleRate() > 0; }));

    const auto id = c.slots (voice)[0].id;
    auto* effect = c.slots (voice)[0].effect;
    const auto prepared = dynamic_cast<FakeEffect&> (*effect).prepared;
    for (const auto& [from, to] : { std::pair { voice, usb }, { usb, afterFader }, { afterFader, kFx1 } })
    {
        c.transferSlot (from, 0, to, 0);
        CHECK (c.slots (to)[0].id == id);
        CHECK (c.slots (to)[0].effect == effect);
        CHECK (c.rackState (to).slots[0].plugin.name == "Présent");
        CHECK (waitUntil ([&] { c.pump(); return c.liveRack (to).latencySamples() == 10 && c.liveRack (from).latencySamples() == 0; }));
    }
    CHECK (dynamic_cast<FakeEffect&> (*effect).prepared == prepared); // jamais réinitialisé
    CHECK (closed == 0);
    CHECK (c.slots (voice).size() == 1);
    CHECK (c.slots (kFx1).size() == 2);

    // La copie est une autre instance, avec les réglages du moment.
    c.copySlot (kFx1, 0, voice, 0);
    CHECK (loader.loadedState == "state-of-fake");
    CHECK (c.slots (voice)[0].effect != effect);
    CHECK (c.slots (voice).size() == 2);
    CHECK (c.slots (kFx1).size() == 2);
    c.transferSlot (voice, 9, usb, 0); // position périmée : sans effet
    c.copySlot (voice, 9, usb, 0);
    CHECK (c.slots (usb).empty());
    c.stop();
}

TEST_CASE ("plugin absent : la scène garde son état et la console fonctionne")
{
    SimulatedBackend backend;
    Loader loader;
    ConsoleController c (backend, loader);
    auto scene = ConsoleState::makeDefault();
    scene.master.insert.slots = { plugin ("Absent"), plugin ("Présent") };
    c.loadScene (scene);
    const auto views = c.slots (kMaster);
    REQUIRE (views.size() == 2);
    CHECK (views[0].effect == nullptr);
    CHECK_FALSE (views[0].problem.empty());

    const auto saved = c.captureScene();
    CHECK (saved.master.insert.slots[0].pluginState == "original");
    CHECK (saved.master.insert.slots[1].pluginState == "state-of-fake");
}

TEST_CASE ("fin d'analyse : un plugin manquant est chargé sans toucher aux autres")
{
    SimulatedBackend backend;
    Loader loader;
    ConsoleController c (backend, loader);
    auto scene = ConsoleState::makeDefault();
    scene.master.insert.slots = { plugin ("Présent"), plugin ("Tardif"), plugin ("Absent") };
    scene.master.insert.slots[1].wet = 0.5f;
    constexpr RackId voice { RackId::Kind::channelPre, 0 };
    scene.channels[0].preFaderInsert.slots = { plugin ("Tardif") };
    c.loadScene (scene, true);
    c.start();
    REQUIRE (waitUntil ([&] { c.pump(); return c.engine().sampleRate() > 0; }));

    const auto before = c.slots (kMaster);
    const auto builtIn = c.slots (kFx1).at (0);
    REQUIRE (before.size() == 3);
    REQUIRE (before[0].effect != nullptr);
    REQUIRE (before[1].effect == nullptr);
    REQUIRE (c.slots (voice)[0].effect == nullptr);
    CHECK (c.liveRack (kMaster).latencySamples() == 10);
    const auto prepared = dynamic_cast<FakeEffect&> (*before[0].effect).prepared;

    int closed = 0;
    c.onEffectAboutToClose = [&] (IRackEffect&) { ++closed; };

    // L'analyse trouve l'un des deux plugins manquants.
    loader.known.insert ("Tardif");
    loader.loadedState.clear();
    loader.attempts = 0;
    c.loadMissingPlugins();
    CHECK (loader.attempts == 3); // les trois slots vides, et eux seuls
    CHECK (loader.loadedState == "original");

    const auto after = c.slots (kMaster);
    REQUIRE (after.size() == 3);
    CHECK (after[1].effect != nullptr);
    CHECK (after[1].problem.empty());
    CHECK (c.slots (voice)[0].effect != nullptr);
    CHECK (after[2].effect == nullptr);
    CHECK_FALSE (after[2].problem.empty());
    for (size_t i = 0; i < after.size(); ++i)
        CHECK (after[i].id == before[i].id);
    CHECK (c.rackState (kMaster).slots[1].wet == 0.5f);
    CHECK (c.liveRack (kMaster).latencySamples() == 20); // le plugin est bien dans la chaîne audio

    // Les effets en service n'ont été ni recréés, ni réinitialisés, ni fermés.
    CHECK (after[0].effect == before[0].effect);
    CHECK (dynamic_cast<FakeEffect&> (*after[0].effect).prepared == prepared);
    CHECK (c.slots (kFx1).at (0).effect == builtIn.effect);
    CHECK (closed == 0);
    c.stop();
}

TEST_CASE ("le sélecteur 1-16 de la console suit l'effet interne")
{
    SimulatedBackend backend;
    Loader loader;
    ConsoleController c (backend, loader);
    REQUIRE (c.consoleEffectSlot() == 0u);
    c.setSlotProgram (kFx1, 0, 9, 0.25f);
    CHECK (c.slots (kFx1)[0].name == spec::kProgramNames[9]);
    c.removeSlot (kFx1, 0);
    CHECK_FALSE (c.consoleEffectSlot().has_value());
}

TEST_SUITE_END();
