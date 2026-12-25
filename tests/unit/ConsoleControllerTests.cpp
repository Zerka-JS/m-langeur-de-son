#include "AudioHelpers.h"
#include "FakeVoicemeeter.h"
#include "control/ConsoleController.h"
#include "control/DjController.h"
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

namespace
{
// Le trajet complet : une platine, la console, Voicemeeter Banana, la sortie A1.
struct BananaSetup
{
    test::FakeVoicemeeter vm;
    VoicemeeterBackend backend { vm.loader() };
    Loader loader;
    test::FakeFiles disk;
    MediaPool pool { disk.decoder() };
    DjEngine decks;
    ConsoleController console { backend, loader };
    DjController dj { decks, pool };

    BananaSetup()
    {
        disk.files["morceau"] = test::makeAudio (30.0, [] (double t) { return 0.5f * (float) std::sin (6.2831853 * 440.0 * t); });
        console.engine().addGuest (decks);
        vm.launch (vmr::editionBanana);
    }
    ~BananaSetup() { console.stop(); }

    bool connect()
    {
        console.start();
        return waitUntil ([&] { pump(); vm.runMixedAudio(); return console.status().state == RouterState::running && console.engine().sampleRate() == 48000.0; });
    }
    void pump() { console.pump(); dj.pump(); }
    // Laisse les réglages arriver, puis rend la crête entendue sur un canal de sortie de Voicemeeter.
    float listen (size_t channel)
    {
        for (int i = 0; i < 40; ++i)
        {
            pump();
            vm.runMixedAudio();
            std::this_thread::sleep_for (std::chrono::milliseconds (3));
        }
        float peak = 0.0f;
        for (int i = 0; i < 20; ++i)
        {
            vm.runMixedAudio();
            for (size_t n = 0; n < 256; ++n)
                peak = std::max (peak, std::abs (vm.busesOut[channel][n]));
        }
        return peak;
    }
};
} // namespace

TEST_CASE_FIXTURE (BananaSetup, "Banana : les platines s'entendent en A1, par ses voies comme par celles qu'il n'a pas")
{
    REQUIRE (connect());
    REQUIRE (dj.load (0, "morceau"));
    REQUIRE (waitUntil ([&] { pump(); vm.runMixedAudio(); return dj.deck (0).isLoaded(); }));
    CHECK (listen (0) == 0.0f);

    // Voie 9/10, l'AUX de Banana. Son bouton A1 est encore éteint dans Voicemeeter, et on sait le dire.
    dj.setCrossfader (-1.0f);
    dj.togglePlay (0);
    CHECK (listen (0) == doctest::Approx (0.0f));
    CHECK (console.silenceReason (7).find ("allumez A1") != std::string::npos);
    console.edit ([] (ConsoleState& s) { s.channels[7].routes[A1] = true; });
    CHECK (listen (0) > 0.2f);
    CHECK (vm.value ("Strip[4].A1") == 1.0f);
    CHECK (console.silenceReason (7).empty());

    // Voie 4 : Banana n'a pas d'entrée 4. Le réglage de la console suffit, A1 y est allumé d'origine.
    console.edit ([] (ConsoleState& s) { s.channels[7].routes[A1] = false; });
    dj.edit (0, [] (DjDeck& d) { d.destination = 3; });
    CHECK (listen (0) > 0.2f);
    CHECK (console.silenceReason (3).empty());
    console.edit ([] (ConsoleState& s) { s.channels[3].mute = true; });
    CHECK (listen (0) < 1.0e-4f);
    CHECK (console.silenceReason (3).find ("MUTE") != std::string::npos);

    // Retour USB (VAIO 3), la destination d'origine du studio.
    dj.edit (0, [] (DjDeck& d) { d.destination = kUsbDestination; });
    CHECK (listen (0) > 0.2f);
    CHECK (console.silenceReason (kUsbDestination).empty());
    vm.userChanges ("Bus[0].Mute", 1.0f);
    CHECK (waitUntil ([&] { pump(); return console.silenceReason (kUsbDestination) == "la sortie A1 est coupée"; }));
}

TEST_CASE_FIXTURE (BananaSetup, "correction du casque : entendue sur la sortie choisie, à travers Banana")
{
    REQUIRE (connect());
    REQUIRE (dj.load (0, "morceau"));
    REQUIRE (waitUntil ([&] { pump(); vm.runMixedAudio(); return dj.deck (0).isLoaded(); }));
    dj.setCrossfader (-1.0f);
    dj.togglePlay (0);
    console.edit ([] (ConsoleState& s) { s.channels[7].routes[A1] = s.channels[7].routes[A2] = true; });
    const float a1 = listen (0), a2 = listen (8);
    REQUIRE (a1 > 0.2f);
    EqSettings eq;
    eq.on = true;
    eq.preampDb = -12.0f;
    eq.addBand ({ EqBand::Type::peak, 8000.0f, 3.0f, 2.0f });
    console.setOutputEq (A2, eq);
    CHECK (console.outputEq (A2) == eq);
    CHECK (listen (8) == doctest::Approx (0.25f * a2).epsilon (0.05));
    CHECK (listen (0) == doctest::Approx (a1).epsilon (0.01));
    eq.on = false;
    console.setOutputEq (A2, eq);
    CHECK (listen (8) == doctest::Approx (a2).epsilon (0.01));
}

TEST_CASE_FIXTURE (BananaSetup, "retard affiché : délai de la sortie principale, bloc et effets")
{
    vm.userChanges ("Option.delay[0]", 500.0f);
    vm.userChanges ("Option.delay[1]", 30.0f);
    REQUIRE (connect());
    REQUIRE (waitUntil ([&] { return backend.timing().has_value(); }));
    pump();
    CHECK (console.outputDelay().addedMs == 500.0);
    CHECK (console.outputDelay().totalMs() == doctest::Approx (500.0 + 1000.0 * 256 / 48000));
    console.edit ([] (ConsoleState& s) { s.master.mainBus = A2; });
    CHECK (console.outputDelay().addedMs == 30.0);
    console.addSlot (kMaster, plugin ("Présent")); // 10 échantillons
    CHECK (waitUntil ([&] { pump(); vm.runMixedAudio(); return console.outputDelay().effectsMs == doctest::Approx (10000.0 / 48000); }));
}

TEST_CASE_FIXTURE (BananaSetup, "retour de la voix : chaque maillon compte, puis tout est mis au plus court")
{
    using Vm = test::FakeVoicemeeter;
    vm.inputDevices  = { { Vm::mme, "Micro" }, { Vm::wdm, "Autre micro" } };
    vm.outputDevices = { { Vm::wdm, "Casque" }, { Vm::mme, "Enceintes" } };
    vm.choosesDevice ("Strip[0]", "Micro");
    vm.choosesDevice ("Strip[1]", "Autre micro");
    vm.choosesDevice ("Bus[0]", "Casque");
    vm.choosesDevice ("Bus[1]", "Enceintes");
    vm.userChanges ("Option.delay[1]", 100.0f);
    REQUIRE (connect());
    REQUIRE (waitUntil ([&] { return backend.timing().has_value(); }));
    pump();
    const double ms = 1000.0 / 48000;

    auto d = console.voiceDelay (A1);
    CHECK (d.micMs == doctest::Approx (1024 * ms)); // le micro le plus lent, par MME
    CHECK (d.outputMs == doctest::Approx (256 * ms)); // A1 donne le rythme : la taille des blocs reçus
    CHECK (d.addedMs == 0.0);
    d = console.voiceDelay (A2);
    CHECK (d.outputMs == doctest::Approx (1024 * ms));
    CHECK (d.addedMs == 100.0);
    CHECK (d.totalMs() == doctest::Approx (100.0 + 2048 * ms));

    console.addSlot ({ RackId::Kind::channelPre, 0 }, plugin ("Présent")); // 10 échantillons
    CHECK (waitUntil ([&] { pump(); vm.runMixedAudio(); return console.voiceDelay (A1).effectsMs == doctest::Approx (10 * ms); }));

    vm.choosesDevice ("Strip[0]", ""); // ne reste que le micro WDM : Windows le livre au mieux toutes les 10 ms
    CHECK (waitUntil ([&] { return console.voiceDelay (A1).micMs == doctest::Approx (512 * ms); }));
    console.minimiseDelay();
    d = console.voiceDelay (A2);
    CHECK (d.addedMs == 0.0);
    CHECK (d.micMs == doctest::Approx (128 * ms));
    CHECK (waitUntil ([&] { return vm.value ("Option.delay[1]") == 0.0f && vm.value ("Option.buffer.wdm") == 128.0f && vm.value ("Option.mode.swift") == 1.0f; }));
    auto t = *backend.timing();
    t.swiftInput = false;
    backend.setTiming (t);
    CHECK (console.voiceDelay (A2).micMs == doctest::Approx (10.0));
}

TEST_CASE_FIXTURE (BananaSetup, "retard au minimum : les cartes quittent MME quand elles existent en WDM")
{
    using Vm = test::FakeVoicemeeter;
    vm.inputDevices  = { { Vm::mme, "Micro" }, { Vm::wdm, "Micro" } };
    vm.outputDevices = { { Vm::mme, "Casque (Carte au nom bien long " }, { Vm::mme, "Enceintes" }, { Vm::wdm, "Casque (Carte au nom bien long et même plus)" } };
    vm.choosesDevice ("Strip[0]", "Micro");
    vm.choosesDevice ("Bus[0]", vm.outputDevices[0].second);
    vm.choosesDevice ("Bus[1]", "Enceintes");
    REQUIRE (connect());
    REQUIRE (waitUntil ([&] { return backend.timing().has_value(); }));
    console.minimiseDelay();
    CHECK (waitUntil ([&] { const std::scoped_lock lock (vm.mutex); return vm.strings["Strip[0].device.wdm"] == "Micro" && vm.strings["Bus[0].device.wdm"] == "Casque (Carte au nom bien long et même plus)"; }));
    const std::scoped_lock lock (vm.mutex);
    CHECK_FALSE (vm.strings.contains ("Bus[1].device.wdm")); // n'existe que par MME : elle y reste
}

TEST_CASE_FIXTURE (BananaSetup, "Banana : il impose ce qu'il a, la console garde le reste")
{
    vm.userChanges ("Strip[3].Gain", -18.0f); // VAIO, voie 7/8
    auto scene = ConsoleState::makeDefault();
    scene.channels[3].faderDb = -6.0f; // entrée 4
    scene.usbReturn.gainDb = -4.0f;    // VAIO 3
    scene.buses[A5].gainDb = -9.0f;
    console.loadScene (scene, true);   // reprise de session
    REQUIRE (connect());
    pump();
    CHECK (console.state().channels[6].faderDb == -18.0f);
    CHECK (console.state().channels[3].faderDb == -6.0f);
    CHECK (console.state().channels[3].routes[A1]);
    CHECK_FALSE (console.state().channels[6].routes[A1]); // éteint dans Voicemeeter
    CHECK (console.state().usbReturn.gainDb == -4.0f);
    CHECK (console.state().buses[A5].gainDb == -9.0f);
    CHECK (backend.params().strips[3].gainDb == -6.0f); // et c'est ce que l'on entend
    CHECK (backend.params().strips[7].gainDb == -4.0f);
    CHECK (vm.writeCount ("Strip[3].Gain") == 0);
    CHECK (vm.writeCount ("Strip[3].A1") == 0);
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

TEST_CASE ("urgence : tout se coupe d'un geste, puis chacun retrouve son réglage")
{
    SimulatedBackend backend;
    Loader loader;
    ConsoleController c (backend, loader);
    c.edit ([] (ConsoleState& s) { s.buses[A3].mute = true; });

    c.setPanic (true);
    c.setPanic (true);
    CHECK (c.isPanic());
    for (const auto& bus : backend.params().buses)
        CHECK (bus.mute);
    CHECK_FALSE (c.captureScene().buses[A1].mute); // une sauvegarde pendant l'urgence reste utilisable
    CHECK (c.captureScene().buses[A3].mute);

    c.loadScene (ConsoleState::makeDefault()); // changer de scène ne relance pas le son
    CHECK (c.isPanic());
    CHECK (backend.params().buses[A1].mute);
    c.edit ([] (ConsoleState& s) { s.buses[B1].mute = true; s.buses[A2].mute = false; });
    c.setPanic (false);
    for (const auto& bus : backend.params().buses)
        CHECK_FALSE (bus.mute);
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
