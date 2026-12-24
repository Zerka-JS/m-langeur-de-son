#include "AudioHelpers.h"
#include "control/DjController.h"

#include <doctest/doctest.h>

using namespace c1202;
using namespace c1202::test;
using Command = DjEngine::Command;

namespace
{
struct EngineFixture
{
    DjEngine engine;
    GuestHarness console { engine };
    EngineFixture() { engine.load (0, makeRamp (10.0)); }
    double position() { return engine.status (0).position; }
    static double seconds (int blocks) { return blocks * GuestHarness::kBlock / kRate; }
};

// Deux morceaux chargés, l'horloge avance à la demande.
struct ControllerFixture
{
    FakeFiles disk;
    MediaPool pool { disk.decoder() };
    DjEngine engine;
    GuestHarness console { engine };
    DjController dj { engine, pool };

    ControllerFixture()
    {
        disk.files["lent"]   = makeBeat (120.0, 0.10, 30.0);
        disk.files["rapide"] = makeBeat (126.0, 0.25, 30.0);
        disk.files["double"] = makeBeat (62.0 * 2.0, 0.0, 30.0);
    }
    void run (double seconds)
    {
        for (int i = 0; i < (int) std::ceil (seconds * kRate / GuestHarness::kBlock); ++i)
        {
            console.run();
            if (i % 3 == 0)
                dj.pump();
        }
        dj.pump();
    }
    bool load (int d, const std::string& path)
    {
        return dj.load (d, path) && waitUntil ([&] { dj.pump(); return dj.deck (d).next == nullptr; }) && (run (0.01), dj.deck (d).isLoaded());
    }
};
} // namespace

TEST_SUITE_BEGIN ("dj");

TEST_CASE_FIXTURE (EngineFixture, "platine à l'arrêt silencieuse, puis lecture à la bonne vitesse")
{
    console.run (20);
    CHECK (peakOf (console.left (7)) == 0.0f);
    engine.send (0, Command::play);
    console.run (100);
    CHECK (position() == doctest::Approx (seconds (100)).epsilon (1.0e-9));
    CHECK (peakOf (console.left (7)) > 0.0f);
    CHECK (peakOf (console.left (0)) == 0.0f); // rien dans les autres voies

    DjParams p;
    p.decks[0].speed = 1.08;
    engine.setParams (p);
    console.run (20); // le temps de rejoindre la nouvelle vitesse
    const double before = position();
    console.run (100);
    CHECK (position() - before == doctest::Approx (1.08 * seconds (100)).epsilon (1.0e-6));
}

TEST_CASE_FIXTURE (EngineFixture, "l'arrêt et le saut tombent à l'échantillon près, sans claquement")
{
    engine.load (0, makeAudio (10.0, [] (double t) { return 0.8f * (float) std::sin (6.283185 * 200.0 * t); }));
    engine.send (0, Command::play);
    console.run (50);
    const float natural = roughness (console.left (7));
    engine.send (0, Command::seek, 3.21345);
    console.run (10);
    CHECK (position() == doctest::Approx (3.21345 + seconds (10)).epsilon (1.0e-9));
    engine.send (0, Command::stop);
    engine.send (0, Command::seek, 2.0);
    console.run (30);
    CHECK (position() == 2.0);
    CHECK (std::abs (console.left (7).back()) < 1.0e-4f);
    CHECK (roughness (console.left (7)) < 1.6f * natural);
}

TEST_CASE_FIXTURE (EngineFixture, "boucle : durée exacte, même quand elle est posée derrière la tête")
{
    engine.send (0, Command::play);
    engine.send (0, Command::seek, 1.0);
    engine.send (0, Command::loop, 1.0, 1.5);
    console.run (1875); // 10 s : 20 tours juste
    CHECK (position() == doctest::Approx (1.0).epsilon (0.0001));
    CHECK (engine.status (0).looping);
    engine.send (0, Command::loop, 0.2, 0.45); // la lecture est déjà plus loin
    console.run();
    CHECK (position() >= 0.2);
    CHECK (position() < 0.46);
    engine.send (0, Command::endLoop);
    console.run (200);
    CHECK (position() > 0.5);
}

TEST_CASE_FIXTURE (EngineFixture, "scratch : le disque suit la main, dans les deux sens, puis repart")
{
    engine.send (0, Command::play);
    engine.send (0, Command::seek, 5.0);
    console.run (40);
    engine.send (0, Command::touch);
    engine.send (0, Command::drag, 4.8);
    console.run (4);
    CHECK (engine.status (0).speed < -1.0); // à l'envers
    console.run (60);
    CHECK (position() == doctest::Approx (4.8).epsilon (0.001));
    console.clear();
    console.run (20);
    CHECK (peakOf (console.left (7)) < 0.02f); // main immobile : silence
    engine.send (0, Command::release);
    console.run (100);
    CHECK (engine.status (0).speed == doctest::Approx (1.0));
    CHECK (engine.status (0).playing);
}

TEST_CASE_FIXTURE (EngineFixture, "fin du morceau : arrêt, et rien ne déborde")
{
    engine.send (0, Command::play);
    engine.send (0, Command::seek, 9.99);
    console.run (30);
    CHECK_FALSE (engine.status (0).playing);
    CHECK (position() == doctest::Approx (10.0));
    engine.send (0, Command::play); // déjà au bout
    console.run (4);
    CHECK_FALSE (engine.status (0).playing);
}

TEST_CASE_FIXTURE (EngineFixture, "table : crossfader, isolateur, écoute au casque et voie de sortie")
{
    engine.load (0, makeAudio (10.0, [] (double t) { return 0.5f * (float) std::sin (6.283185 * 60.0 * t); }));
    engine.send (0, Command::play);
    DjParams p;
    const auto level = [&] (int destination)
    {
        engine.setParams (p);
        console.run (100);
        console.clear();
        console.run (40);
        return peakOf (console.left (destination));
    };
    CHECK (level (7) == doctest::Approx (0.5f).epsilon (0.02)); // plein niveau au centre
    p.crossfader = -1.0f;
    CHECK (level (7) == doctest::Approx (0.5f).epsilon (0.02));
    p.crossfader = 1.0f;
    CHECK (level (7) < 0.001f);
    p.decks[0].cue = true; // le casque entend la platine, crossfader fermé
    CHECK (level (7) < 0.001f);
    CHECK (console.run());
    CHECK (peakOf (console.cue[0]) == doctest::Approx (0.5f).epsilon (0.05));
    p.crossfader = 0.0f;
    p.decks[0].low = 0.0f;
    CHECK (level (7) < 0.02f); // grave coupé
    p.decks[0].low = 1.0f;
    p.decks[0].filter = 1.0f; // passe-haut à fond
    CHECK (level (7) < 0.01f);
    p.decks[0].filter = 0.0f;
    p.decks[0].destination = kUsbDestination;
    CHECK (level (7) == 0.0f);
    CHECK (peakOf (console.left (kUsbDestination)) == doctest::Approx (0.5f).epsilon (0.02));
}

TEST_CASE_FIXTURE (EngineFixture, "changer de morceau : les ordres de l'ancien ne touchent pas le nouveau")
{
    engine.send (0, Command::play);
    engine.load (0, makeRamp (5.0), 1.5);
    console.run (10);
    CHECK_FALSE (engine.status (0).playing);
    CHECK (position() == 1.5);
    engine.load (0, nullptr);
    engine.send (0, Command::play);
    console.run (10);
    CHECK_FALSE (engine.status (0).playing);
}

TEST_CASE_FIXTURE (ControllerFixture, "un morceau qui joue n'est jamais remplacé")
{
    REQUIRE (load (0, "lent"));
    CHECK (dj.deck (0).info.bpm == doctest::Approx (120.0));
    dj.togglePlay (0);
    run (0.1);
    CHECK_FALSE (dj.load (0, "rapide"));
    CHECK (dj.deck (0).path == "lent");
    dj.eject (0);
    CHECK (dj.deck (0).isLoaded());

    CHECK_FALSE (load (1, "absent"));
    CHECK (dj.deck (1).error == "Fichier introuvable.");
    dj.stopAll();
    run (0.05);
    CHECK_FALSE (dj.isPlaying());
    CHECK (load (0, "rapide"));
}

TEST_CASE_FIXTURE (ControllerFixture, "CUE : pose le repère à l'arrêt, y revient en lecture, l'écoute tant qu'on tient")
{
    REQUIRE (load (0, "lent"));
    dj.seek (0, 2.5);
    dj.cueDown (0); // même avant que l'audio ait bougé
    dj.cueUp (0);
    CHECK (dj.deck (0).info.cue == 2.5);
    dj.togglePlay (0);
    run (0.5);
    dj.cueDown (0);
    dj.cueUp (0);
    run (0.05);
    CHECK_FALSE (dj.deck (0).playing);
    CHECK (dj.position (0) == 2.5);
    dj.cueDown (0);
    run (0.3);
    CHECK (dj.position (0) > 2.7);
    dj.cueUp (0);
    run (0.05);
    CHECK (dj.position (0) == 2.5);
    dj.cueDown (0); // CUE tenu puis PLAY : la lecture continue
    dj.togglePlay (0);
    CHECK_FALSE (dj.deck (0).playing); // PLAY bascule ce que CUE avait lancé...
}

TEST_CASE_FIXTURE (ControllerFixture, "synchronisation : même tempo, temps alignés, et ils le restent")
{
    REQUIRE (load (0, "lent"));
    REQUIRE (load (1, "rapide"));
    dj.togglePlay (0);
    run (1.03);
    dj.toggleSync (1);
    CHECK (dj.bpm (1) == doctest::Approx (120.0));
    dj.togglePlay (1);
    run (3.0);
    // L'écart entre les temps des deux morceaux, mesuré sur les positions exactes du moteur.
    const auto offset = [&]
    {
        const auto a = engine.status (0), b = engine.status (1);
        const auto& ia = dj.deck (0).info;
        const auto& ib = dj.deck (1).info;
        return std::abs (std::remainder ((a.position - ia.firstBeat) * ia.bpm / 60.0 - (b.position - ib.firstBeat) * ib.bpm / 60.0, 1.0));
    };
    CHECK (offset() < 0.02); // moins de 10 ms
    dj.setTempo (0, 1.05); // la platine maîtresse accélère : l'autre suit
    run (4.0);
    CHECK (dj.bpm (1) == doctest::Approx (126.0));
    CHECK (offset() < 0.02);
    dj.setTempo (1, 1.0); // toucher au tempo reprend la main
    CHECK_FALSE (dj.deck (1).sync);
}

TEST_CASE_FIXTURE (ControllerFixture, "boucles et repères se calent sur les temps")
{
    REQUIRE (load (0, "lent"));
    const double first = dj.deck (0).info.firstBeat;
    const auto isOnBeat = [&] (double t) { return std::abs (std::remainder (t - first, 0.5)) < 1.0e-6; };
    dj.togglePlay (0);
    run (2.33);
    dj.toggleBeatLoop (0, 4.0);
    CHECK (dj.deck (0).looping);
    CHECK (isOnBeat (dj.deck (0).loop[0]));
    CHECK (dj.deck (0).loop[1] - dj.deck (0).loop[0] == doctest::Approx (2.0));
    CHECK (dj.deck (0).loop[0] <= dj.position (0));
    dj.resizeLoop (0, 0.5);
    CHECK (dj.deck (0).loop[1] - dj.deck (0).loop[0] == doctest::Approx (1.0));
    run (3.0);
    CHECK (dj.position (0) < dj.deck (0).loop[1] + 0.02);
    dj.toggleBeatLoop (0, 2.0); // même longueur : la boucle s'ouvre
    CHECK_FALSE (dj.deck (0).looping);
    dj.hotCue (0, 3);
    REQUIRE (dj.deck (0).info.hotCues[3].has_value());
    CHECK (isOnBeat (*dj.deck (0).info.hotCues[3]));
    run (1.0);
    dj.hotCue (0, 3);
    CHECK (dj.position (0) == *dj.deck (0).info.hotCues[3]);
    dj.clearHotCue (0, 3);
    CHECK_FALSE (dj.deck (0).info.hotCues[3].has_value());
}

TEST_CASE_FIXTURE (ControllerFixture, "tempo corrigé à la main ou au doigt")
{
    REQUIRE (load (0, "lent"));
    dj.setBpm (0, 60.0);
    CHECK (dj.deck (0).info.bpm == 60.0);
    for (const double wrong : { 0.0, -5.0, 5000.0, std::nan ("") })
        dj.setBpm (0, wrong);
    CHECK (dj.deck (0).info.bpm == 60.0);
    for (int i = 0; i < 8; ++i)
        dj.tapTempo (0, 10.0 + i * 0.5);
    CHECK (dj.deck (0).info.bpm == doctest::Approx (120.0));
}

TEST_CASE_FIXTURE (ControllerFixture, "les morceaux gardent leurs repères d'une session à l'autre")
{
    REQUIRE (load (0, "lent"));
    dj.seek (0, 4.0);
    dj.hotCue (0, 1);
    dj.cueDown (0);
    dj.edit (0, [] (DjDeck& d) { d.destination = 5; });
    dj.folder = "C:\\Musique\\été";
    const auto saved = dj.toJson();

    DjEngine otherEngine;
    GuestHarness otherConsole (otherEngine);
    DjController other (otherEngine, pool);
    other.restore (saved);
    CHECK (other.folder == dj.folder);
    CHECK (other.deck (0).destination == 5);
    REQUIRE (waitUntil ([&] { other.pump(); return other.deck (0).isLoaded(); }));
    CHECK (other.deck (0).info == dj.deck (0).info);
    CHECK (other.position (0) == 4.0); // sur son repère, à l'arrêt
    CHECK_FALSE (other.isPlaying());

    for (const char* broken : { "", "{", "[]", R"({"decks":[{"destination":"x"},3],"tracks":{"a":[1]}})" })
        other.restore (broken);
    CHECK (other.deck (0).destination == 5);
}

TEST_CASE_FIXTURE (ControllerFixture, "enregistrement du set : la sortie principale de la console")
{
    TemporaryFolder folder;
    CHECK_FALSE (dj.startRecording ("/proc/interdit/x.wav", kRate));
    REQUIRE (dj.startRecording (fromPath (folder.path / "set.wav"), kRate));
    std::vector<float> l (480, 0.25f), r (480, -0.25f), silence (480, 0.0f);
    BusBlock block;
    block.numSamples = 480;
    for (auto& bus : block.channels)
        bus = { silence.data(), silence.data() };
    block.channels[2] = { l.data(), r.data() };
    for (int i = 0; i < 100; ++i)
        engine.captureBuses (block, 2);
    CHECK (dj.recording()->seconds() == doctest::Approx (1.0));
    const auto path = dj.stopRecording();
    engine.captureBuses (block, 2);
    const auto back = readWav (path);
    CHECK (back.length() == 48000);
    CHECK (back.channels[1][47000] == doctest::Approx (-0.25f));
    CHECK (dj.stopRecording().empty());
}

TEST_SUITE_END();
