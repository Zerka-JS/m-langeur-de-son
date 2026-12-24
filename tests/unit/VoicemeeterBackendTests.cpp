#include "FakeVoicemeeter.h"
#include "TestHelpers.h"
#include "routing/voicemeeter/VoicemeeterBackend.h"

#include <doctest/doctest.h>

using namespace c1202;
using namespace std::chrono_literals;
using test::FakeVoicemeeter;
using test::waitUntil;

TEST_SUITE_BEGIN ("voicemeeter");

namespace
{
struct Recorder final : IRouterAudioProcessor
{
    void processStrips (const StripBlock& b) noexcept override
    {
        ++stripBlocks;
        lastFader0 = b.faderGain[0];
        lastAudible0 = b.audible[0];
        for (const auto& s : b.channels)
            for (auto* side : s)
                for (int i = 0; side != nullptr && i < b.numSamples; ++i)
                    side[i] *= 2.0f;
    }
    void processBuses (const BusBlock& b) noexcept override
    {
        ++busBlocks;
        orderIsRight = orderIsRight && stripBlocks == busBlocks;
        b.channels[B1][0][0] = 9.0f;
    }
    std::atomic<int> stripBlocks { 0 }, busBlocks { 0 };
    std::atomic<float> lastFader0 { -1.0f };
    std::atomic<bool> lastAudible0 { false }, orderIsRight { true };
};

struct Setup
{
    FakeVoicemeeter vm;
    Recorder recorder;
    VoicemeeterBackend backend { vm.loader() };

    bool connect (int edition = vmr::editionPotato)
    {
        vm.launch (edition);
        backend.start (recorder);
        return waitUntil ([this] { return backend.status().isConnected(); });
    }
    bool stateIs (RouterState s) { return waitUntil ([this, s] { return backend.status().state == s; }); }
    ~Setup() { backend.stop(); }
};
} // namespace

TEST_CASE ("Voicemeeter absent, puis installé, puis lancé depuis l'assistant")
{
    Setup s;
    s.vm.installed = false;
    s.backend.start (s.recorder);
    REQUIRE (s.stateIs (RouterState::engineMissing));
    const auto items = s.backend.diagnose();
    CHECK (std::any_of (items.begin(), items.end(), [] (const auto& i) { return i.action == RepairAction::openPotatoPage; }));
    CHECK (std::any_of (items.begin(), items.end(), [] (const auto& i) { return i.action == RepairAction::openBananaPage; }));

    s.vm.installed = true;
    REQUIRE (s.stateIs (RouterState::engineNotRunning));
    CHECK (s.backend.repair (RepairAction::launchPotato));
    REQUIRE (waitUntil ([&] { return s.backend.status().isConnected(); }));
    CHECK (s.vm.launches == 1);
    CHECK (s.backend.status().engineVersion == "3.1.2.9");
    CHECK (s.vm.logins == 1);
    s.backend.stop();
    CHECK (s.vm.logouts == 1);
}

TEST_CASE ("Voicemeeter Standard est refusé clairement, puis Banana est lancé depuis l'assistant")
{
    Setup s;
    s.vm.launch (1);
    s.backend.start (s.recorder);
    REQUIRE (s.stateIs (RouterState::wrongEdition));
    CHECK (s.backend.status().message.find ("Standard") != std::string::npos);
    const auto items = s.backend.diagnose();
    CHECK (std::any_of (items.begin(), items.end(), [] (const auto& i) { return i.action == RepairAction::launchBanana; }));
    CHECK (s.backend.repair (RepairAction::launchBanana));
    REQUIRE (waitUntil ([&] { return s.backend.status().isConnected(); }));
    CHECK (s.backend.status().engineName == "Voicemeeter Banana");
}

TEST_CASE ("Banana : chaque strip et chaque bus à sa place, le reste jamais touché")
{
    Setup s;
    s.vm.launch (vmr::editionBanana);
    s.vm.parameters["Strip[3].Gain"].value = -12.0f; // VAIO, strip 6 de la console
    s.vm.parameters["Bus[4].Mute"].value = 1.0f;     // B2
    REQUIRE (s.connect (vmr::editionBanana));
    CHECK (s.backend.status().layout == kBananaLayout);
    CHECK (s.backend.params().strips[5].gainDb == -12.0f);
    CHECK (s.backend.params().buses[B2].mute);

    // Ni l'entrée 4 (index 3) ni le bus A4 (index 3) : à ces places, Banana range VAIO et B1.
    s.backend.setStripGain (3, -33.0f);
    s.backend.setStripSolo (7, true);
    s.backend.setBusGain (A4, -33.0f);
    s.backend.setRoute (0, B3, true);
    s.backend.setStripGain (6, -5.0f);
    s.backend.setBusGain (B1, -7.0f);
    s.backend.setRoute (5, B2, true);
    REQUIRE (waitUntil ([&] { return s.vm.value ("Strip[4].Gain") == -5.0f && s.vm.value ("Bus[3].Gain") == -7.0f && s.vm.value ("Strip[3].B2") == 1.0f; }));
    CHECK (s.vm.value ("Strip[3].Gain") == -12.0f);
    CHECK (s.vm.writeCount ("Strip[3].Gain") == 0);
    CHECK (s.vm.writeCount ("Bus[3].Gain") == 1);

    s.vm.userChanges ("Bus[3].Mute", 1.0f);
    CHECK (waitUntil ([&] { return s.backend.params().buses[B1].mute; }));
    CHECK (waitUntil ([&] { return s.backend.readLevels().buses[B1].left == 0.5f; }));

    // Un périphérique choisi pour A4 attend Potato ; celui de A2 part tout de suite.
    DeviceAssignments wanted;
    wanted.outputs[A2] = "wdm:Casque";
    wanted.outputs[A4] = "wdm:Enceintes";
    s.backend.setDeviceAssignments (wanted);
    const auto device = [&s] (const char* name) { const std::scoped_lock lock (s.vm.mutex); return s.vm.strings[name]; };
    REQUIRE (waitUntil ([&] { return device ("Bus[1].device.wdm") == "Casque"; }));
    CHECK (device ("Bus[3].device.wdm").empty());
    s.vm.launch();
    CHECK (waitUntil ([&] { return device ("Bus[3].device.wdm") == "Enceintes"; }));
}

TEST_CASE ("Banana : canaux audio, que l'API en fournisse 22 ou 34")
{
    for (const bool all : { false, true })
    {
        CAPTURE (all);
        Setup s;
        s.vm.bananaSendsAllBuffers = all;
        REQUIRE (s.connect (vmr::editionBanana));
        REQUIRE (waitUntil ([&] { return s.vm.callbackActive.load(); }));
        for (auto& c : s.vm.strips)
            std::fill (c.begin(), c.end(), 0.25f);
        s.vm.runAudio();
        REQUIRE (s.stateIs (RouterState::running));
        for (const int treated : { 0, 1, 2, 3, 4, 5, 6, 7, 14, 15 })
            CHECK (s.vm.stripsOut[(size_t) treated][10] == 0.5f);
        for (const int untouched : { 8, 10, 13, 16, 18, 21 })
            CHECK (s.vm.stripsOut[(size_t) untouched][10] == 0.25f);
        CHECK (s.vm.busesOut[24][0] == 9.0f); // B1
        CHECK (s.vm.busesOut[40][0] == 0.0f);
    }
}

TEST_CASE ("passer de Banana à Potato sans quitter la console")
{
    Setup s;
    REQUIRE (s.connect (vmr::editionBanana));
    const auto first = s.backend.connectionCount();
    s.vm.launch (vmr::editionPotato);
    REQUIRE (waitUntil ([&] { return s.backend.status().isConnected() && s.backend.connectionCount() == first + 1; }));
    CHECK (s.backend.status().engineName == "Voicemeeter Potato");
    CHECK (s.backend.status().layout == RouterLayout {});
    s.backend.setBusGain (A4, -4.0f);
    CHECK (waitUntil ([&] { return s.vm.value ("Bus[3].Gain") == -4.0f; }));
}

TEST_CASE ("synchronisation dans les deux sens")
{
    Setup s;
    s.vm.parameters["Strip[2].Gain"].value = -12.0f;
    s.vm.parameters["Bus[5].Mute"].value = 1.0f;
    REQUIRE (s.connect());
    CHECK (s.backend.params().strips[2].gainDb == -12.0f); // lu à la connexion
    CHECK (s.backend.params().buses[B1].mute);

    s.backend.setStripGain (0, -6.5f);
    s.backend.setRoute (0, B2, true);
    CHECK (s.backend.params().strips[0].gainDb == -6.5f); // visible tout de suite
    CHECK (waitUntil ([&] { return s.vm.value ("Strip[0].Gain") == -6.5f && s.vm.value ("Strip[0].B2") == 1.0f; }));

    s.vm.userChanges ("Strip[4].Mute", 1.0f);
    s.vm.userChanges ("Bus[0].Gain", 3.0f);
    CHECK (waitUntil ([&] { const auto p = s.backend.params(); return p.strips[4].mute && p.buses[A1].gainDb == 3.0f; }));
}

TEST_CASE ("un fader en mouvement ne revient jamais en arrière")
{
    Setup s;
    REQUIRE (s.connect());
    for (int i = 0; i < 40; ++i)
    {
        const float db = -40.0f + (float) i;
        s.backend.setStripGain (0, db);
        std::this_thread::sleep_for (8ms);
        REQUIRE (s.backend.params().strips[0].gainDb == db);
    }
    std::this_thread::sleep_for (400ms);
    CHECK (s.backend.params().strips[0].gainDb == -1.0f);
    CHECK (s.vm.value ("Strip[0].Gain") == -1.0f);
}

TEST_CASE ("audio : inserts, ordre, canaux surround intacts, gain et mute transmis")
{
    Setup s;
    REQUIRE (s.connect());
    REQUIRE (waitUntil ([&] { return s.vm.callbackActive.load(); }));
    s.backend.setStripGain (0, -20.0f);
    s.backend.setStripMute (0, true);
    REQUIRE (waitUntil ([&] { return s.vm.value ("Strip[0].Mute") == 1.0f; }));
    std::this_thread::sleep_for (50ms);

    for (auto& c : s.vm.strips)
        std::fill (c.begin(), c.end(), 0.25f);
    s.vm.runAudio();
    REQUIRE (s.stateIs (RouterState::running));
    CHECK (s.backend.status().sampleRate == 48000.0);
    CHECK (s.backend.status().blockSize == 256);

    for (const int treated : { 0, 1, 8, 9, 10, 11, 18, 19, 26, 27 })
        CHECK (s.vm.stripsOut[(size_t) treated][10] == 0.5f);
    for (const int untouched : { 12, 17, 20, 25, 33 }) // canaux 3 à 8 des entrées virtuelles
        CHECK (s.vm.stripsOut[(size_t) untouched][10] == 0.25f);
    CHECK (s.vm.busesOut[40][0] == 9.0f);
    CHECK (s.recorder.lastFader0 == doctest::Approx (0.1f));
    CHECK_FALSE (s.recorder.lastAudible0);
    CHECK (s.recorder.orderIsRight);
}

TEST_CASE ("reconnexion automatique, Login unique, et Voicemeeter fait foi au retour")
{
    Setup s;
    REQUIRE (s.connect());
    const auto first = s.backend.connectionCount();
    s.vm.quit();
    REQUIRE (s.stateIs (RouterState::engineNotRunning));
    s.vm.userChanges ("Strip[1].Gain", -33.0f);
    s.vm.launch();
    REQUIRE (waitUntil ([&] { return s.backend.status().isConnected(); }));
    CHECK (s.backend.connectionCount() == first + 1);
    CHECK (s.backend.params().strips[1].gainDb == -33.0f);
    CHECK (waitUntil ([&] { return s.vm.callbackActive.load(); }));
    CHECK (s.vm.logins == 1);
}

TEST_CASE ("changement de périphérique : le flux est relancé")
{
    Setup s;
    REQUIRE (s.connect());
    REQUIRE (waitUntil ([&] { return s.vm.starts >= 1; }));
    const int before = s.vm.starts;
    s.vm.sendCommand (vmr::change);
    CHECK (waitUntil ([&] { return s.vm.starts > before; }, 1s));
}

TEST_CASE ("insert déjà pris par une autre application")
{
    Setup s;
    s.vm.otherAppUsesInserts = true;
    REQUIRE (s.connect());
    const auto items = s.backend.diagnose();
    CHECK (std::any_of (items.begin(), items.end(), [] (const auto& i) { return i.detail.find ("AutreAppli") != std::string::npos; }));
    s.vm.otherAppUsesInserts = false;
    CHECK (waitUntil ([&] { return s.vm.callbackActive.load(); }));
}

TEST_CASE ("niveaux, périphériques accentués et état de licence honnête")
{
    Setup s;
    REQUIRE (s.connect());
    CHECK (waitUntil ([&] { return s.backend.readLevels().buses[B1].left == 0.5f; }));
    const auto devices = s.backend.devices();
    REQUIRE (devices.size() == 2);
    CHECK (devices[1].id == "wdm:Voicemeeter Input (été)");

    auto wanted = s.backend.deviceAssignments();
    wanted.outputs[0] = devices[1].id;
    s.backend.setDeviceAssignments (wanted);
    CHECK (waitUntil ([&] { const std::scoped_lock lock (s.vm.mutex); return s.vm.strings["Bus[0].device.wdm"] == "Voicemeeter Input (été)"; }));
    CHECK (s.backend.status().licenseNotice.find ("ne communique pas") != std::string::npos);
}

TEST_SUITE_END();
