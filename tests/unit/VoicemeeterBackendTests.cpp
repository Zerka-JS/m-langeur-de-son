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
                for (int i = 0; i < b.numSamples; ++i)
                    side[i] *= 2.0f;
        if (const int s = injectStrip; s >= 0)
            for (auto* side : b.channels[(size_t) s])
                std::fill_n (side, b.numSamples, 0.5f);
    }
    void processBuses (const BusBlock& b) noexcept override
    {
        ++busBlocks;
        orderIsRight = orderIsRight && stripBlocks == busBlocks;
        if (injectStrip < 0)
            b.channels[B1][0][0] = 9.0f;
    }
    std::atomic<int> stripBlocks { 0 }, busBlocks { 0 }, injectStrip { -1 };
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
    // Tout ce qui a été demandé est écrit, et le thread audio l'a sous les yeux.
    void settle() { std::this_thread::sleep_for (80ms); }
    // Ce que la console ajoute dans une voie, comme le ferait une platine, puis la sortie `channel` de Voicemeeter.
    float play (int strip, int channel)
    {
        recorder.injectStrip = strip;
        for (int i = 0; i < 20; ++i)
            vm.runMixedAudio();
        recorder.injectStrip = -1;
        return vm.busesOut[(size_t) channel][200];
    }
    EngineTiming timing()
    {
        waitUntil ([this] { return backend.timing().has_value(); });
        return backend.timing().value_or (EngineTiming {});
    }
    template <typename Change> void changeTiming (Change&& change)
    {
        auto t = timing();
        change (t);
        backend.setTiming (t);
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
    CHECK (std::any_of (items.begin(), items.end(), [] (const auto& i) { return i.action == RepairAction::openDownloadPage; }));

    s.vm.installed = true;
    REQUIRE (s.stateIs (RouterState::engineNotRunning));
    const auto offers = s.backend.diagnose();
    for (const auto edition : { RepairAction::launchBanana, RepairAction::launchPotato })
        CHECK (std::any_of (offers.begin(), offers.end(), [edition] (const auto& i) { return i.action == edition; }));
    CHECK (s.backend.repair (RepairAction::launchPotato));
    REQUIRE (waitUntil ([&] { return s.backend.status().isConnected(); }));
    CHECK (s.vm.launches == 1);
    CHECK (s.backend.status().engineVersion == "3.1.2.9");
    CHECK (s.vm.logins == 1);
    s.backend.stop();
    CHECK (s.vm.logouts == 1);
}

TEST_CASE ("Voicemeeter Standard est refusé clairement")
{
    Setup s;
    s.vm.launch (vmr::editionStandard);
    s.backend.start (s.recorder);
    REQUIRE (s.stateIs (RouterState::wrongEdition));
    CHECK (s.backend.status().message.find ("Standard") != std::string::npos);
    CHECK (s.backend.repair (RepairAction::launchBanana));
    CHECK (waitUntil ([&] { return s.backend.status().isConnected(); }));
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

TEST_CASE ("Banana : ses cinq voies et cinq bus tombent au bon endroit")
{
    Setup s;
    s.vm.launch (vmr::editionBanana);
    s.vm.userChanges ("Strip[3].Gain", -12.0f); // VAIO
    s.vm.userChanges ("Strip[4].Mute", 1.0f);   // AUX
    s.vm.userChanges ("Bus[4].Gain", -5.0f);    // B2
    s.vm.userChanges ("Strip[4].B1", 1.0f);
    REQUIRE (s.connect (vmr::editionBanana));

    const auto status = s.backend.status();
    CHECK (status.engineName == "Voicemeeter Banana");
    CHECK (status.layout.strips == std::array<bool, kNumStrips> { true, true, true, false, false, true, true, false });
    CHECK (status.layout.buses == RouteMask { true, true, true, false, false, true, true, false });

    const auto p = s.backend.params();
    CHECK (p.strips[5].gainDb == -12.0f);
    CHECK (p.strips[6].mute);
    CHECK (p.strips[6].routes[B1]);
    CHECK (p.buses[B2].gainDb == -5.0f);
    CHECK (p.strips[3].gainDb == 0.0f); // l'entrée 4 de la console n'est pas Strip[3], qui est VAIO

    s.backend.setStripGain (6, -3.0f);
    s.backend.setRoute (6, B2, true);
    s.backend.setRoute (5, A3, true);
    s.backend.setBusMute (B1, true);
    CHECK (waitUntil ([&] { return s.vm.value ("Strip[4].Gain") == -3.0f && s.vm.value ("Strip[4].B2") == 1.0f
                                && s.vm.value ("Strip[3].A3") == 1.0f && s.vm.value ("Bus[3].Mute") == 1.0f; }));
}

TEST_CASE ("Banana : les réglages des voies absentes ne touchent jamais Voicemeeter")
{
    Setup s;
    REQUIRE (s.connect (vmr::editionBanana));
    for (const int absent : { 3, 4, 7 })
    {
        s.backend.setStripGain (absent, -20.0f);
        s.backend.setStripMute (absent, true);
        s.backend.setStripSolo (absent, true);
        s.backend.setRoute (absent, A1, true);
    }
    for (const int absent : { A4, A5, B3 })
        s.backend.setBusGain (absent, -20.0f);
    auto wanted = s.backend.deviceAssignments();
    wanted.inputs[3] = wanted.outputs[3] = "wdm:Micro USB";
    s.backend.setDeviceAssignments (wanted);
    s.settle();
    CHECK (s.backend.params().strips[7].gainDb == -20.0f); // gardé pour nous
    {
        const std::scoped_lock lock (s.vm.mutex);
        for (const auto& [name, parameter] : s.vm.parameters)
        {
            CAPTURE (name);
            CHECK (parameter.writes == 0);
        }
        CHECK (s.vm.strings.empty());
    }

    // L'édition change en cours de route : Potato a cette entrée, le choix lui parvient enfin.
    s.vm.quit();
    REQUIRE (s.stateIs (RouterState::engineNotRunning));
    s.vm.launch (vmr::editionPotato);
    CHECK (waitUntil ([&] { const std::scoped_lock lock (s.vm.mutex); return s.vm.strings["Strip[3].device.wdm"] == "Micro USB"; }));
    CHECK (s.backend.status().engineName == "Voicemeeter Potato");
    CHECK (s.backend.status().layout == RouterLayout {});
}

TEST_CASE ("Banana : les inserts traitent les bons canaux")
{
    Setup s;
    REQUIRE (s.connect (vmr::editionBanana));
    REQUIRE (waitUntil ([&] { return s.vm.callbackActive.load(); }));
    for (auto* side : { &s.vm.strips, &s.vm.buses })
        for (auto& c : *side)
            std::fill (c.begin(), c.end(), 0.25f);
    s.vm.runAudio();
    for (const int treated : { 0, 1, 2, 3, 4, 5, 6, 7, 14, 15 })
        CHECK (s.vm.stripsOut[(size_t) treated][10] == 0.5f);
    for (const int untouched : { 8, 13, 16, 21, 22, 33 }) // canaux 3 à 8 de VAIO et AUX, puis ceux que Banana n'emploie pas
        CHECK (s.vm.stripsOut[(size_t) untouched][10] == 0.25f);
    CHECK (s.vm.busesOut[24][0] == 9.0f); // B1
    CHECK (s.vm.busesOut[40][0] == 0.25f);
    CHECK (s.recorder.orderIsRight);
}

TEST_CASE ("Banana : une voie absente s'entend quand même, avec fader, mute, solo et sorties")
{
    Setup s;
    REQUIRE (s.connect (vmr::editionBanana));
    REQUIRE (waitUntil ([&] { return s.vm.callbackActive.load(); }));
    constexpr int a1 = 0, a2 = 8, b2 = 32;
    s.backend.setRoute (7, A1, true);
    s.settle();
    CHECK (s.play (7, a1) == doctest::Approx (0.5f));
    CHECK (s.vm.busesOut[1][200] == doctest::Approx (0.5f));
    CHECK (s.vm.busesOut[a2][200] == 0.0f);
    CHECK (waitUntil ([&] { return s.backend.readLevels().strips[7].left == doctest::Approx (0.5f); }));

    s.backend.setStripGain (7, -20.0f);
    s.backend.setRoute (7, A1, false);
    s.backend.setRoute (7, B2, true);
    s.settle();
    CHECK (s.play (7, b2) == doctest::Approx (0.05f));
    CHECK (s.vm.busesOut[a1][200] == doctest::Approx (0.0f));

    s.backend.setStripMute (7, true);
    s.settle();
    CHECK (s.play (7, b2) == doctest::Approx (0.0f));

    // Une voie que Voicemeeter ignore passe en solo : ses propres voies doivent se taire, sans qu'on
    // touche à leurs réglages.
    s.backend.setStripMute (7, false);
    s.backend.setRoute (5, A1, true);
    s.settle();
    CHECK (s.play (5, a1) == doctest::Approx (0.5f));
    s.backend.setStripSolo (7, true);
    s.settle();
    CHECK (s.play (5, a1) == doctest::Approx (0.0f));
    CHECK (s.play (7, b2) == doctest::Approx (0.05f));
    CHECK (s.vm.value ("Strip[3].Mute") == 0.0f);

    // Et l'inverse : solo sur VAIO, la voie absente se tait.
    s.backend.setStripSolo (7, false);
    s.backend.setStripSolo (5, true);
    s.settle();
    CHECK (s.play (7, b2) == doctest::Approx (0.0f));
    CHECK (s.play (5, a1) == doctest::Approx (0.5f));
}

TEST_CASE ("délais : lus, réglés, bornés et remis à zéro")
{
    Setup s;
    s.vm.launch (vmr::editionBanana);
    s.vm.userChanges ("Option.delay[0]", 500.0f);
    s.vm.userChanges ("Bus[3].EQ.on", 1.0f); // B1
    s.vm.userChanges ("Bus[3].EQ.channel[1].Delay", 120.0f);
    s.vm.userChanges ("Bus[1].EQ.channel[0].Delay", 80.0f); // égaliseur coupé : ce délai ne s'entend pas
    CHECK_FALSE (s.backend.timing().has_value());
    REQUIRE (s.connect (vmr::editionBanana));

    CHECK (s.timing().delayMs[0] == 500.0f);
    CHECK (s.timing().busDelayMs (B1) == 120.0f);
    CHECK (s.timing().busDelayMs (A2) == 0.0f);
    CHECK (s.timing().longestDelayMs() == 500.0f);
    const auto items = s.backend.diagnose();
    CHECK (std::any_of (items.begin(), items.end(), [] (const auto& i)
    {
        return i.action == RepairAction::openTimingSettings && i.severity == DiagnosticItem::Severity::warning && i.detail.find ("A1 500 ms, B1 120 ms") != std::string::npos;
    }));

    s.changeTiming ([] (EngineTiming& t) { t.removeDelays(); });
    CHECK (s.timing().longestDelayMs() == 0.0f); // visible tout de suite
    CHECK (waitUntil ([&] { return s.vm.value ("Option.delay[0]") == 0.0f && s.vm.value ("Bus[3].EQ.channel[1].Delay") == 0.0f; }));
    CHECK (s.vm.value ("Command.Restart") == 0.0f); // un délai se règle sans couper le son

    s.changeTiming ([] (EngineTiming& t) { t.delayMs[1] = 9000.0f; t.delayMs[2] = -5.0f; t.delayMs[4] = 50.0f; });
    CHECK (waitUntil ([&] { return s.vm.value ("Option.delay[1]") == EngineTiming::kMaxDelayMs; }));
    CHECK (s.vm.value ("Option.delay[2]") == 0.0f);
    CHECK_FALSE (s.vm.has ("Option.delay[4]")); // Banana n'a pas A5

    s.vm.userChanges ("Option.delay[2]", 40.0f); // réglé dans Voicemeeter
    CHECK (waitUntil ([&] { return s.timing().delayMs[2] == 40.0f; }));
}

TEST_CASE ("tampons : réglés d'un coup, puis une seule relance du moteur audio")
{
    Setup s;
    REQUIRE (s.connect (vmr::editionBanana));
    const auto buffer = [&] (AudioDriver d) { return s.timing().buffers[(size_t) d]; };
    CHECK (buffer (AudioDriver::mme) == 1024);
    CHECK (buffer (AudioDriver::wdm) == 512);

    s.changeTiming ([] (EngineTiming& t) { t.setBuffers (128); t.exclusiveInput = t.swiftInput = true; });
    CHECK (waitUntil ([&] { return s.vm.writeCount ("Command.Restart") == 1; }));
    CHECK (s.vm.value ("Option.buffer.wdm") == 128.0f);
    CHECK (s.vm.value ("Option.buffer.ks") == 128.0f);
    CHECK (s.vm.value ("Option.buffer.mme") == 512.0f); // le plus court qui lui serve
    CHECK (s.vm.value ("Option.mode.exclusif") == 1.0f);
    CHECK (s.vm.value ("Option.mode.swift") == 1.0f);
    CHECK (s.vm.writeCount ("Option.buffer.asio") == 0); // laissé au pilote
    std::this_thread::sleep_for (500ms);
    CHECK (s.vm.writeCount ("Command.Restart") == 1);

    s.changeTiming ([] (EngineTiming& t) { t.buffers[(size_t) AudioDriver::wdm] = 5; t.buffers[(size_t) AudioDriver::asio] = 256; });
    CHECK (waitUntil ([&] { return s.vm.writeCount ("Command.Restart") == 2; }));
    CHECK (s.vm.value ("Option.buffer.wdm") == (float) EngineTiming::kMinBuffer);
    s.changeTiming ([] (EngineTiming& t) { t.buffers[(size_t) AudioDriver::asio] = 0; });
    CHECK (waitUntil ([&] { return s.vm.value ("Option.buffer.asio") == 0.0f; }));

    // Un réglage inchangé n'écrit rien : rouvrir le panneau ne coupe jamais le son.
    waitUntil ([&] { return s.vm.writeCount ("Command.Restart") == 3; });
    s.changeTiming ([] (EngineTiming&) {});
    std::this_thread::sleep_for (300ms);
    CHECK (s.vm.writeCount ("Command.Restart") == 3);
}

TEST_CASE ("cartes en service : nom et pilote, quand c'est certain")
{
    using Vm = FakeVoicemeeter;
    const std::string longName = "Microphone (Interface de studio été 2027)"; // MME n'en garde que 31 caractères
    Setup s;
    s.vm.inputDevices  = { { Vm::mme, "Microphone (Interface de studio" }, { Vm::wdm, longName }, { Vm::ks, "Micro KS" } };
    s.vm.outputDevices = { { Vm::mme, "Casque" }, { Vm::wdm, "Casque" }, { Vm::wdm, "Enceintes" }, { Vm::asio, "Pilote de studio" } };
    s.vm.choosesDevice ("Strip[0]", "Microphone (Interface de studio");
    s.vm.choosesDevice ("Bus[0]", "Enceintes");
    s.vm.choosesDevice ("Bus[1]", "Casque");
    CHECK (s.backend.devicesInUse().outputs[A1].name.empty());
    REQUIRE (s.connect (vmr::editionBanana));

    auto used = s.backend.devicesInUse();
    CHECK (used.inputs[0].driver == AudioDriver::mme);
    CHECK (used.inputs[0].choice (AudioDriver::wdm) == "wdm:" + longName);
    CHECK (used.inputs[0].choice (AudioDriver::ks).empty());
    CHECK (used.inputs[0].canLeaveMme());
    CHECK (used.inputs[1].name.empty());
    CHECK (used.outputs[A1].driver == AudioDriver::wdm);
    CHECK_FALSE (used.outputs[A1].canLeaveMme());
    // « Casque » existe sous deux pilotes : on ne prétend pas savoir, mais on peut proposer.
    CHECK (used.outputs[A2].name == "Casque");
    CHECK_FALSE (used.outputs[A2].driver.has_value());
    CHECK (used.outputs[A2].canLeaveMme());
    const auto items = s.backend.diagnose();
    CHECK (std::any_of (items.begin(), items.end(), [] (const auto& i) { return i.action == RepairAction::openTimingSettings && i.detail.find ("MME") != std::string::npos; }));

    // Changer de pilote garde la carte, et prévaut ensuite sur l'ambiguïté.
    s.backend.selectDriver (true, 0, AudioDriver::wdm);
    s.backend.selectDriver (false, A2, AudioDriver::wdm);
    s.backend.selectDriver (false, A1, AudioDriver::asio); // cette carte n'a pas d'ASIO : sans effet
    s.backend.selectDriver (false, A5, AudioDriver::wdm);  // ni Banana de A5
    used = s.backend.devicesInUse(); // visible tout de suite
    CHECK (used.inputs[0].driver == AudioDriver::wdm);
    CHECK (used.inputs[0].choice (AudioDriver::mme) == "mme:Microphone (Interface de studio");
    CHECK (used.outputs[A2].driver == AudioDriver::wdm);
    CHECK (waitUntil ([&] { const std::scoped_lock lock (s.vm.mutex); return s.vm.strings["Strip[0].device.wdm"] == longName && s.vm.strings["Bus[1].device.wdm"] == "Casque"; }));
    CHECK_FALSE ([&] { const std::scoped_lock lock (s.vm.mutex); return s.vm.strings.contains ("Bus[0].device.asio"); }());

    // Rien n'avait été imposé par la console : elle ne se met pas à le faire au prochain démarrage.
    CHECK (s.backend.deviceAssignments() == DeviceAssignments {});

    // Un choix fait ensuite dans Voicemeeter est suivi.
    s.vm.choosesDevice ("Bus[1]", "Enceintes");
    CHECK (waitUntil ([&] { return s.backend.devicesInUse().outputs[A2].name == "Enceintes"; }));
}

TEST_CASE ("pilote de A1 : la taille des blocs départage deux pilotes")
{
    Setup s;
    s.vm.outputDevices = { { FakeVoicemeeter::mme, "Casque" }, { FakeVoicemeeter::wdm, "Casque" } };
    s.vm.choosesDevice ("Bus[0]", "Casque");
    REQUIRE (s.connect (vmr::editionBanana));
    CHECK_FALSE (s.backend.devicesInUse().outputs[A1].driver.has_value());
    CHECK (waitUntil ([&] { s.vm.runAudio (512); return s.backend.devicesInUse().outputs[A1].driver == AudioDriver::wdm; }));
}

TEST_CASE ("cartes jumelles aux noms coupés : aucun pilote proposé au hasard")
{
    Setup s;
    s.vm.inputDevices = { { FakeVoicemeeter::mme, "Microphone (Interface de studio" }, { FakeVoicemeeter::wdm, "Microphone (Interface de studio 1)" }, { FakeVoicemeeter::wdm, "Microphone (Interface de studio 2)" } };
    s.vm.choosesDevice ("Strip[0]", "Microphone (Interface de studio");
    REQUIRE (s.connect (vmr::editionBanana));
    CHECK (s.backend.devicesInUse().inputs[0].driver == AudioDriver::mme);
    CHECK_FALSE (s.backend.devicesInUse().inputs[0].canLeaveMme());
}

TEST_CASE ("un périphérique imposé par la console garde le pilote choisi ensuite")
{
    Setup s;
    s.vm.outputDevices = { { FakeVoicemeeter::mme, "Casque" }, { FakeVoicemeeter::wdm, "Casque" } };
    DeviceAssignments wanted;
    wanted.outputs[A1] = "mme:Casque";
    s.backend.setDeviceAssignments (wanted);
    REQUIRE (s.connect (vmr::editionBanana));
    REQUIRE (waitUntil ([&] { return s.backend.devicesInUse().outputs[A1].name == "Casque"; }));
    s.backend.selectDriver (false, A1, AudioDriver::wdm);
    CHECK (s.backend.deviceAssignments().outputs[A1] == "wdm:Casque");
}

TEST_SUITE_END();
