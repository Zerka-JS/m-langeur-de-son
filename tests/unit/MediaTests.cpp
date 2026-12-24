#include "AudioHelpers.h"
#include "core/dsp/SincReader.h"

#include <doctest/doctest.h>

using namespace c1202;
using namespace c1202::test;

TEST_SUITE_BEGIN ("media");

TEST_CASE ("lecture à vitesse variable : exacte sur un échantillon, fidèle entre deux")
{
    const auto& reader = dsp::SincReader::shared();
    const auto sine = makeAudio (0.1, [] (double t) { return (float) std::sin (6.283185307 * 5000.0 * t); });
    float l = 0, r = 0, worst = 0;
    reader.read (*sine, 100.0, l, r);
    CHECK (l == sine->channels[0][100]);
    CHECK (r == l); // mono : les deux côtés
    for (double p = 50.0; p < 4000.0; p += 1.37)
    {
        reader.read (*sine, p, l, r);
        worst = std::max (worst, std::abs (l - (float) std::sin (6.283185307 * 5000.0 * p / kRate)));
    }
    CHECK (worst < 0.004f);
    for (const double outside : { -5.0, -0.5, 4799.5, 4800.0, 1.0e7 }) // hors du fichier : jamais de lecture au-delà
        reader.read (*sine, outside, l, r);
    // Un cheveu avant un échantillon entier : la fraction arrondie en float vaudrait 1, hors de la table.
    for (const int i : { 50, 100, 3000 }) // loin des bords, où le filtre a tous ses voisins
    {
        reader.read (*sine, std::nextafter ((double) i, 0.0), l, r);
        CHECK (l == doctest::Approx (sine->channels[0][(size_t) i]).epsilon (0.001).scale (1.0));
    }
}

TEST_CASE ("tempo et position des temps")
{
    for (const auto& [bpm, first] : { std::pair { 128.0, 0.21 }, { 95.5, 0.05 }, { 140.0, 0.0 }, { 122.37, 0.4 }, { 174.0, 0.1 } })
    {
        CAPTURE (bpm);
        const auto analysis = analyseAudio (*makeBeat (bpm, first, 60.0));
        // Un tempo très rapide peut être donné de moitié : c'est l'usage, et un bouton le double.
        const double found = std::abs (analysis.bpm * 2.0 - bpm) < 1.0 ? analysis.bpm * 2.0 : analysis.bpm;
        CHECK (found == doctest::Approx (bpm).epsilon (0.0003));
        const double beat = 60.0 / bpm, error = std::remainder (analysis.firstBeat - first, beat);
        CHECK (std::abs (error) < 0.012);
    }
}

TEST_CASE ("pas de pulsation, pas de tempo inventé")
{
    CHECK (analyseAudio (*makeAudio (20.0, [] (double) { return 0.0f; })).bpm == 0.0);
    CHECK (analyseAudio (*makeAudio (20.0, [] (double t) { return 0.3f * (float) std::sin (6.283 * 440.0 * t); })).bpm == 0.0);
    CHECK (analyseAudio (AudioData {}).bins.empty());
}

TEST_CASE ("forme d'onde, crête et niveau")
{
    const auto a = analyseAudio (*makeAudio (10.0, [] (double t) { return t < 5.0 ? 0.0f : 0.5f * (float) std::sin (6.283185 * 80.0 * t); }));
    CHECK (a.bins.size() == 1875u);
    CHECK (a.bins[100].high == 0);
    CHECK (a.bins[1500].bass > 3 * a.bins[1500].treble);
    CHECK (a.peak == doctest::Approx (0.5f).epsilon (0.01));
    CHECK (a.loudnessDb == doctest::Approx (-9.03f).epsilon (0.02)); // les passages forts, pas la moyenne
}

TEST_CASE ("enregistrement sur disque, relu à l'identique")
{
    TemporaryFolder folder;
    const auto path = fromPath (folder.path / "sous dossier" / "été.wav");
    {
        DiskRecorder recorder (path, kRate, 2);
        REQUIRE_FALSE (recorder.hasFailed());
        std::vector<float> l (480), r (480);
        for (int block = 0; block < 100; ++block)
        {
            for (int i = 0; i < 480; ++i)
            {
                l[(size_t) i] = (float) (block * 480 + i) / 48000.0f;
                r[(size_t) i] = -l[(size_t) i];
            }
            recorder.push (l.data(), r.data(), 480);
        }
        CHECK (recorder.seconds() == doctest::Approx (1.0));
        // Lisible avant même d'être fermé : une coupure de courant n'emporte pas la prise.
        CHECK (waitUntil ([&] { return readWav (path).length() > 40000; }));
        recorder.finish();
        CHECK (recorder.droppedBlocks() == 0u);
        CHECK (recorder.peaks (0).size() == 46u);
        recorder.push (l.data(), r.data(), 480); // l'audio peut avoir un bloc de retard : sans effet
    }
    const auto back = readWav (path);
    REQUIRE (back.length() == 48000);
    CHECK (back.isStereo());
    CHECK (back.channels[0][31234] == doctest::Approx (31234.0f / 48000.0f));
    CHECK (back.channels[1][31234] == doctest::Approx (-31234.0f / 48000.0f));

    CHECK (DiskRecorder (folder.impossible(), kRate, 1).hasFailed());
}

TEST_CASE ("les fichiers se chargent une fois, et un échec n'est pas définitif")
{
    FakeFiles disk;
    disk.files["a"] = makeRamp (1.0);
    MediaPool pool (disk.decoder());
    const auto a = pool.request ("a"), again = pool.request ("a");
    CHECK (a == again);
    REQUIRE (waitUntil ([&] { return a->isReady(); }));
    CHECK (a->audio->length() == 48000);
    CHECK (disk.reads == 1);

    const auto missing = pool.request ("b");
    REQUIRE (waitUntil ([&] { return missing->hasFailed(); }));
    CHECK (missing->error == "Fichier introuvable.");
    disk.files["b"] = makeRamp (1.0);
    const auto retried = pool.request ("b");
    CHECK (waitUntil ([&] { return retried->isReady(); }));
}

TEST_SUITE_END();
