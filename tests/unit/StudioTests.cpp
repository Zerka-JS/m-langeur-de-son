#include "AudioHelpers.h"
#include "control/StudioController.h"

#include <doctest/doctest.h>

using namespace c1202;
using namespace c1202::test;

namespace
{
constexpr int kOut = kUsbDestination;

StudioClip makeClip (double start, double length, double offset = 0.0)
{
    StudioClip c;
    c.path   = "son";
    c.name   = "son";
    c.start  = start;
    c.length = length;
    c.offset = offset;
    return c;
}

StudioPlan::Clip planClip (std::shared_ptr<const AudioData> audio, double start, double length, double offset = 0.0)
{
    return { std::move (audio), start, offset, length, 0.0, 0.0, 1.0f };
}

std::unique_ptr<StudioPlan> planOf (std::vector<StudioPlan::Clip> clips)
{
    auto plan = std::make_unique<StudioPlan>();
    plan->tracks.push_back ({});
    plan->tracks[0].clips = std::move (clips);
    return plan;
}

struct EngineFixture
{
    StudioEngine engine;
    GuestHarness console { engine };
    static double seconds (int blocks) { return blocks * GuestHarness::kBlock / kRate; }
    float sample (size_t i) { return console.left (kOut)[i]; }
};

struct ControllerFixture
{
    TemporaryFolder folder;
    FakeFiles disk;
    MediaPool pool { disk.decoder() };
    StudioEngine engine;
    EngineHarness console { &engine };
    StudioController studio { engine, console.engine, pool, fromPath (folder.path) };
    std::int64_t clock = 0;
    static constexpr int kBlock = EngineHarness::kBlock;

    ControllerFixture()
    {
        disk.files["/sons/basse.wav"]    = makeRamp (4.0);
        disk.files["/sons/batterie.wav"] = makeRamp (6.0);
    }
    // Fait tourner la vraie console : l'entrée de la voie 1 est une rampe, `clock` en donne le rang.
    void run (double seconds)
    {
        for (int block = 0; block < (int) std::ceil (seconds * kRate / kBlock); ++block)
        {
            for (auto& side : console.in[0])
                for (int i = 0; i < kBlock; ++i)
                    side[(size_t) i] = (float) (clock + i) * kRampStep;
            clock += kBlock;
            console.runBlock();
            studio.pump();
        }
    }
    void importAll (const std::vector<std::string>& paths, double start = 0.0)
    {
        studio.import (paths, start);
        REQUIRE (waitUntil ([&] { studio.pump(); return studio.pendingImports() == 0; }));
    }
};
} // namespace

TEST_SUITE_BEGIN ("studio");

TEST_CASE ("couper, rogner, effacer : rien ne bouge autour")
{
    StudioProject p;
    const auto track = p.addTrack ("Voix")->id;
    const auto id = p.addClip (track, makeClip (2.0, 8.0, 1.0))->id;
    const auto right = p.splitClip (id, 5.0);
    REQUIRE (right != 0);
    CHECK (p.clip (id)->end() == 5.0);
    CHECK (p.clip (right)->start == 5.0);
    CHECK (p.clip (right)->offset == 4.0);
    CHECK (p.clip (right)->end() == 10.0);
    CHECK (p.splitClip (id, 9.0) == 0); // hors du clip

    p.trimStart (id, 0.0); // une seconde seulement est disponible avant
    CHECK (p.clip (id)->start == 1.0);
    CHECK (p.clip (id)->offset == 0.0);
    CHECK (p.clip (id)->end() == 5.0);
    p.trimEnd (right, 100.0, 9.0); // pas au-delà du fichier
    CHECK (p.clip (right)->end() == 10.0);

    p.eraseRange (track, 4.0, 6.0);
    CHECK (p.clip (id)->end() == 4.0);
    CHECK (p.track (track)->clips.size() == 2u);
    CHECK (p.track (track)->clips.back().start == 6.0);
    CHECK (p.track (track)->clips.back().offset == 5.0);
    p.eraseRange (track, 7.0, 8.0); // au milieu : le clip s'ouvre
    CHECK (p.track (track)->clips.size() == 3u);

    p.trimStart (999, 0.0); // identifiants périmés
    p.moveClip (999, 0.0, track);
    p.removeTrack (999);
    CHECK (p.end() == 10.0);
}

TEST_CASE ("fondu croisé, fondus trop longs, soixante-quatre pistes")
{
    StudioProject p;
    const auto track = p.addTrack ("A")->id;
    const auto a = p.addClip (track, makeClip (0.0, 4.0))->id, b = p.addClip (track, makeClip (3.0, 4.0))->id;
    CHECK (p.crossfade (b, a)); // dans n'importe quel ordre
    CHECK (p.clip (a)->fadeOut == doctest::Approx (1.0));
    CHECK (p.clip (b)->fadeIn == doctest::Approx (1.0));
    p.trimEnd (a, 0.5, 4.0);
    CHECK (p.clip (a)->fadeOut <= 0.5);
    CHECK_FALSE (p.crossfade (a, b)); // ne se touchent plus

    while (p.addTrack ("x") != nullptr) {}
    CHECK (p.tracks.size() == 64u);
    p.removeTrack (p.tracks[10].id);
    CHECK (p.addTrack ("y")->slot == 10);
}

TEST_CASE ("projet : aller-retour, chemins relatifs, fichiers abîmés")
{
    StudioProject p;
    p.name = "Été \"live\"";
    p.bpm  = 97.5;
    auto* t = p.addTrack ("Voix");
    t->input  = { RecordSource::Kind::bus, 3 };
    t->output = 4;
    t->pan    = -0.25f;
    t->volumeCurve = { { 1.0, -6.0f }, { 2.0, 0.0f } };
    TemporaryFolder folder;
    auto clip = makeClip (1.0, 2.0, 0.5);
    clip.path   = fromPath (folder.path / "Sons" / "prise é.wav");
    clip.fadeIn = 0.25;
    p.addClip (t->id, clip);

    const auto text = studio::toJson (p, fromPath (folder.path));
    CHECK (text.find (fromPath (folder.path)) == std::string::npos); // relatif
    const auto back = studio::fromJson (text, fromPath (folder.path));
    REQUIRE (back.project.has_value());
    CHECK (*back.project == p);
    const auto moved = studio::fromJson (text, fromPath (folder.path / "ailleurs"));
    REQUIRE (moved.project.has_value());
    CHECK (moved.project->tracks[0].clips[0].path == fromPath (folder.path / "ailleurs" / "Sons" / "prise é.wav"));

    for (const char* broken : { "", "{", "[1]", "{}", R"({"format":"autre","version":1})", R"({"format":"console1202.studio","version":99})" })
    {
        const auto result = studio::fromJson (broken);
        CHECK_FALSE (result.project.has_value());
        CHECK_FALSE (result.error.empty());
    }
    const auto odd = studio::fromJson (R"({"format":"console1202.studio","version":1,"bpm":-4,"tracks":[{"name":3,"volume":"x","slot":900,"clips":[{"path":""},{"path":"a","length":-1}]},7]})");
    REQUIRE (odd.project.has_value());
    CHECK (odd.project->bpm >= 30.0);
    for (const auto& track : odd.project->tracks)
        CHECK (track.clips.empty());
}

TEST_CASE_FIXTURE (EngineFixture, "lecture à l'échantillon près ; une coupe ne s'entend pas")
{
    const auto ramp = makeRamp (10.0);
    engine.publish (planOf ({ planClip (ramp, 0.5, 2.0, 1.0) }));
    engine.play();
    console.run (400);
    CHECK (sample (23999) == 0.0f);
    CHECK (sample (24000) == doctest::Approx (48000 * kRampStep));
    CHECK (engine.status().position == doctest::Approx (seconds (400)));

    const auto whole = console.left (kOut);
    engine.stop();
    engine.seek (0.0);
    console.run (2);
    console.clear();
    engine.publish (planOf ({ planClip (ramp, 0.5, 0.7331, 1.0), planClip (ramp, 1.2331, 1.2669, 1.7331) }));
    engine.play();
    console.run (400);
    CHECK (console.left (kOut) == whole);
}

TEST_CASE_FIXTURE (EngineFixture, "fichier à une autre fréquence : même hauteur, même durée")
{
    const auto wave = [] (double t) { return 0.5f * (float) std::sin (6.283185307 * 1000.0 * t); };
    engine.publish (planOf ({ planClip (makeAudio (2.0, wave, 44100.0), 0.0, 2.0) }));
    engine.play();
    console.run (380);
    float worst = 0.0f;
    for (size_t i = 1000; i < 95000; ++i)
        worst = std::max (worst, std::abs (sample (i) - wave ((double) i / kRate)));
    CHECK (worst < 0.002f);
    CHECK (std::abs (sample (96010)) < 1.0e-6f);
}

TEST_CASE_FIXTURE (EngineFixture, "boucle : chaque tour rejoue exactement les mêmes échantillons")
{
    auto plan = planOf ({ planClip (makeRamp (10.0), 0.0, 10.0) });
    plan->looping   = true;
    plan->loopStart = 0.25;
    plan->loopEnd   = 0.75;
    engine.publish (std::move (plan));
    engine.play();
    console.run (500);
    for (size_t i = 36000; i < 120000; i += 777)
        REQUIRE (sample (i) == sample (i - 24000));
    CHECK (engine.status().position < 0.75);
}

TEST_CASE_FIXTURE (EngineFixture, "déplacement et arrêt sans claquement")
{
    engine.publish (planOf ({ planClip (makeAudio (10.0, [] (double t) { return 0.8f * (float) std::cos (6.283185 * 100.0 * t); }), 0.0, 10.0) }));
    engine.play();
    console.run (20);
    engine.seek (5.0037);
    console.run (20);
    engine.stop();
    console.run (20);
    std::vector<float> after (console.left (kOut).begin() + 256, console.left (kOut).end());
    CHECK (roughness (after) < 0.03f);
    CHECK (after.back() == 0.0f);
    CHECK_FALSE (engine.status().playing);
}

TEST_CASE_FIXTURE (EngineFixture, "volume, panoramique, automation et fondu")
{
    const auto one = makeAudio (10.0, [] (double) { return 1.0f; });
    auto plan = planOf ({ planClip (one, 0.0, 10.0) });
    auto& t = plan->tracks[0];
    t.gain  = 0.5f;
    t.right = 0.5f;
    t.curve = { { 1.0, 0.0f }, { 2.0, -20.0f } };
    t.clips[0].fadeIn = 0.5;
    engine.publish (std::move (plan));
    engine.play();
    console.run (420);
    CHECK (sample (12000) == doctest::Approx (0.5f * 0.7071f).epsilon (0.001)); // milieu du fondu
    CHECK (sample (40000) == doctest::Approx (0.5f));
    CHECK (console.out[(size_t) kOut][1][40000] == doctest::Approx (0.25f));
    CHECK (sample (72000) == doctest::Approx (0.5f * 0.3162f).epsilon (0.001)); // à mi-chemin : −10 dB
    CHECK (sample (100000) == doctest::Approx (0.05f));

    CHECK (automationAt ({}, 3.0) == 0.0f);
    CHECK (automationAt ({ { 1.0, -5.0f } }, 0.0) == -5.0f);
}

TEST_CASE_FIXTURE (EngineFixture, "métronome et décompte")
{
    auto plan = planOf ({ planClip (makeAudio (4.0, [] (double) { return 0.001f; }), 0.0, 4.0) });
    plan->tracks[0].output = 0;
    plan->metronome = true;
    engine.publish (std::move (plan));
    engine.play (2.0); // une mesure avant de partir
    console.run (370);
    CHECK (engine.status().countingIn);
    CHECK (engine.status().position == 0.0);
    CHECK (peakOf (console.left (0)) == 0.0f);
    for (const size_t beat : { 0u, 24000u, 48000u, 72000u })
    {
        const std::vector<float> around (console.left (kOut).begin() + (long) beat, console.left (kOut).begin() + (long) beat + 400);
        CHECK (peakOf (around) > 0.1f);
        const std::vector<float> rest (console.left (kOut).begin() + (long) beat + 4000, console.left (kOut).begin() + (long) beat + 20000);
        CHECK (peakOf (rest) == 0.0f);
    }
    console.run (100);
    CHECK_FALSE (engine.status().countingIn);
    CHECK (console.left (0)[95999] == 0.0f);
    CHECK (console.left (0)[96100] == doctest::Approx (0.001f));
}

TEST_CASE_FIXTURE (ControllerFixture, "annuler et refaire ; un fader glissé ne compte que pour un pas")
{
    studio.edit ("Ajouter une piste", [] (auto& p) { p.addTrack ("A"); });
    const auto id = studio.project().tracks[0].id;
    for (int i = 0; i < 20; ++i)
        studio.edit ("Volume", [&] (auto& p) { p.track (id)->volumeDb = (float) -i; }, "volume");
    CHECK (studio.undoLabel() == "Volume");
    studio.undo();
    CHECK (studio.project().track (id)->volumeDb == 0.0f);
    studio.redo();
    CHECK (studio.project().track (id)->volumeDb == -19.0f);
    studio.undo();
    studio.adjust ([] (auto& p) { p.loopEnd = 3.0; });
    studio.undo();
    CHECK (studio.project().tracks.empty());
    CHECK (studio.project().loopEnd == 3.0); // la boucle n'est pas une édition
    CHECK_FALSE (studio.canUndo());
    studio.undo();
}

TEST_CASE_FIXTURE (ControllerFixture, "import : une piste par fichier, un échec n'empêche pas les autres")
{
    importAll ({ "/sons/basse.wav", "/absent.wav", "/sons/batterie.wav" }, 1.0);
    REQUIRE (studio.project().tracks.size() == 2u);
    CHECK (studio.project().tracks[0].name == "basse");
    CHECK (studio.project().tracks[1].clips[0].length == doctest::Approx (6.0));
    CHECK (studio.project().tracks[1].clips[0].start == 1.0);
    CHECK (studio.takeMessage() == "absent : Fichier introuvable.");
    CHECK (studio.takeMessage().empty());
    CHECK (studio.project().end() == doctest::Approx (7.0));
}

TEST_CASE_FIXTURE (ControllerFixture, "le studio traverse la console, et le mélangeur garde la main")
{
    importAll ({ "/sons/basse.wav" });
    studio.play();
    run (0.5);
    CHECK (studio.isPlaying());
    CHECK (studio.position() == doctest::Approx (0.5).epsilon (0.02));
    run (4.0);
    CHECK (studio.isPlaying()); // au-delà du dernier clip, la tête continue
    studio.seek (1.0);
    CHECK (studio.position() == 1.0); // sans attendre l'audio
    studio.stop();
    run (0.05);
    CHECK_FALSE (studio.isPlaying());
    CHECK (studio.position() == doctest::Approx (1.0));
}

TEST_CASE_FIXTURE (ControllerFixture, "enregistrer : la prise est à sa place, latence comprise")
{
    std::string error;
    CHECK_FALSE (studio.startRecording (error));
    CHECK_FALSE (error.empty());

    studio.edit ("Piste", [] (auto& p)
    {
        auto* t = p.addTrack ("Voix : 1/2");
        t->input = { RecordSource::Kind::input, 0 };
        t->armed = true;
    });
    studio.seek (1.0);
    run (0.05);
    const auto before = clock;
    REQUIRE (studio.startRecording (error));
    run (0.5);
    REQUIRE (studio.liveTakes().size() == 1u);
    CHECK (studio.liveTakes()[0].length == doctest::Approx (0.5).epsilon (0.01));
    CHECK (waitUntil ([&] { studio.pump(); return ! studio.liveTakes()[0].peaks->empty(); }));
    studio.undo(); // sans effet pendant une prise
    CHECK (studio.project().tracks.size() == 1u);
    studio.stop();
    run (0.02);
    CHECK_FALSE (studio.isRecording());

    const auto& track = studio.project().tracks[0];
    REQUIRE (track.clips.size() == 1u);
    const auto& clip = track.clips[0];
    CHECK (clip.start == doctest::Approx (1.0));
    const auto file = readWav (clip.path);
    CHECK (file.channels[1].empty()); // voie mono, fichier mono
    // Ce qui arrive à l'entrée à l'instant T a été joué sur ce qu'on entendait deux blocs plus tôt.
    const auto first = (size_t) std::llround (clip.offset * kRate);
    CHECK (first >= (size_t) (2 * kBlock));
    CHECK (std::llround (file.channels[0][first] / kRampStep) == doctest::Approx ((double) before + (double) first).epsilon (0.0001));

    const auto path = clip.path;
    studio.undo();
    CHECK (studio.project().tracks[0].clips.empty());
    CHECK (std::filesystem::exists (toPath (path))); // annuler n'efface jamais un enregistrement
}

TEST_CASE_FIXTURE (ControllerFixture, "décompte interrompu : ni clip, ni fichier")
{
    studio.edit ("Piste", [] (auto& p)
    {
        auto* t = p.addTrack ("Voix");
        t->input = { RecordSource::Kind::bus, 0 };
        t->armed = true;
        p.countIn = true;
    });
    std::string error;
    REQUIRE (studio.startRecording (error));
    run (0.5);
    CHECK (studio.isCountingIn());
    studio.stop();
    run (0.05);
    CHECK_FALSE (studio.isRecording());
    CHECK (studio.project().tracks[0].clips.empty());
    CHECK (std::filesystem::is_empty (folder.path));
}

TEST_CASE_FIXTURE (ControllerFixture, "export : le même mixage, plus vite que le temps réel")
{
    importAll ({ "/sons/basse.wav", "/sons/batterie.wav" });
    studio.edit ("Volume", [] (auto& p) { p.tracks[1].volumeDb = -6.0206f; p.tracks[1].output = 0; });
    const auto path = fromPath (folder.path / "mix.wav");
    CHECK_FALSE (studio.startExport (path, 2.0, 2.0));
    REQUIRE (studio.startExport (path, 0.5, 3.0));
    REQUIRE (waitUntil ([&] { return studio.exporting()->isFinished(); }));
    CHECK (studio.exporting()->succeeded());
    CHECK (studio.exporting()->progress() == 1.0f);
    studio.clearExport();
    const auto file = readWav (path);
    REQUIRE (file.length() == 120000);
    CHECK (file.channels[0][1000] == doctest::Approx (1.5f * 25000 * kRampStep).epsilon (0.0005));
    CHECK (file.isStereo());
}

TEST_CASE_FIXTURE (ControllerFixture, "ouvrir un projet : les sons manquants sont signalés, le reste joue")
{
    StudioProject p;
    const auto id = p.addTrack ("A")->id;
    auto good = makeClip (0.0, 2.0), lost = makeClip (3.0, 2.0);
    good.path = "/sons/basse.wav";
    lost.path = "/perdu.wav";
    p.addClip (id, good);
    p.addClip (id, lost);
    studio.open (p);
    std::string message;
    REQUIRE (waitUntil ([&] { studio.pump(); const auto m = studio.takeMessage(); message = m.empty() ? message : m; return ! message.empty(); }));
    CHECK (message == "perdu.wav : Fichier introuvable.");
    REQUIRE (waitUntil ([&] { return studio.media ("/sons/basse.wav")->isReady(); }));
    CHECK (studio.project().tracks[0].clips.size() == 2u); // le clip attend le retour de son fichier
}

TEST_SUITE_END();
