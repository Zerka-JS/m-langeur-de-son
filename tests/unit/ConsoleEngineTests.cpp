#include "TestHelpers.h"

#include <doctest/doctest.h>

using namespace c1202;
using test::EngineHarness;
using test::FakeEffect;

TEST_SUITE_BEGIN ("engine");

namespace
{
ConsoleState neutral()
{
    auto s = ConsoleState::makeDefault();
    for (auto& c : s.channels)
        c.auxPreFader = false;
    return s;
}
} // namespace

TEST_CASE ("à zéro, la console est transparente et n'ajoute aucune latence")
{
    EngineHarness h;
    h.engine.setState (neutral());
    h.settle();
    for (const int strip : { 0, 4, 5, 6, 7 })
    {
        CAPTURE (strip);
        const auto out = h.impulse ({ strip }, A1);
        CHECK (test::nonZeroPositions (out) == std::vector<size_t> { 0 });
        CHECK (out[0] == doctest::Approx (1.0f).epsilon (0.001));
    }
    CHECK (h.engine.latency().total() == 0);
}

TEST_CASE ("avant préparation, l'audio passe sans traitement")
{
    ConsoleEngine engine;
    std::vector<float> l (64, 0.5f), r (64, 0.5f);
    StripBlock b;
    b.numSamples = 64;
    b.sampleRate = test::kRate;
    std::vector<std::vector<float>> others (14, std::vector<float> (64));
    b.channels[0] = { l.data(), r.data() };
    for (size_t s = 1; s < 8; ++s)
        b.channels[s] = { others[(s - 1) * 2].data(), others[(s - 1) * 2 + 1].data() };
    engine.processStrips (b);
    CHECK (l[63] == 0.5f);
}

TEST_CASE ("gain, PAD et source mono")
{
    EngineHarness h;
    auto s = neutral();
    s.channels[0].gainDb = 6.0206f;
    s.channels[0].pad = true;
    h.engine.setState (s);
    h.setInput (0, 0.4f, 0.0f);
    h.settle();
    CHECK (h.last (A1, 0) == doctest::Approx (0.08f).epsilon (0.01));
    CHECK (h.last (A1, 1) == doctest::Approx (0.08f).epsilon (0.01)); // voie mono : centrée

    s.channels[0].gainDb = 0.0f;
    s.channels[0].pad = false;
    s.channels[0].monoSource = MonoSource::sum;
    h.engine.setState (s);
    h.settle();
    CHECK (h.last (A1) == doctest::Approx (0.2f).epsilon (0.01));
    CHECK (h.engine.readChannelPeak (0) > 0.19f);
}

TEST_CASE ("panoramique des voies mono et balance des voies stéréo")
{
    EngineHarness h;
    auto s = neutral();
    s.channels[0].pan = -1.0f;
    s.channels[6].pan = 1.0f;
    h.engine.setState (s);
    h.setInput (0, 0.5f, 0.5f);
    h.settle();
    CHECK (h.last (A1, 0) == doctest::Approx (0.5f * std::sqrt (2.0f)).epsilon (0.01));
    CHECK (std::abs (h.last (A1, 1)) < 1e-4f);

    h.setInput (0, 0.0f, 0.0f);
    h.setInput (5, 0.5f, 0.3f);
    h.settle();
    CHECK (std::abs (h.last (A1, 0)) < 1e-3f);
    CHECK (h.last (A1, 1) == doctest::Approx (0.3f).epsilon (0.01));
}

TEST_CASE ("PDC : des inserts de latences différentes restent alignés")
{
    EngineHarness h;
    h.engine.channelRack (0, ConsoleEngine::InsertPoint::preFader).setEntries ({ test::entry (std::make_shared<FakeEffect> (1.0f, 300)) });
    h.engine.channelRack (1, ConsoleEngine::InsertPoint::postFader).setEntries ({ test::entry (std::make_shared<FakeEffect> (1.0f, 45)) });
    auto s = neutral();
    h.engine.setState (s);
    h.settle();

    // Voies 1 et 2, une voie stéréo et le retour USB : tout doit sortir au même échantillon.
    auto out = h.impulse ({ 0, 1, 5, 7 }, A1);
    CHECK (test::nonZeroPositions (out) == std::vector<size_t> { 345 });
    CHECK (out[345] == doctest::Approx (4.0f).epsilon (0.01));
    CHECK (h.engine.latency().strips == 345);

    s.latencyCompensation = false;
    h.engine.setState (s);
    h.settle();
    out = h.impulse ({ 0, 1, 5 }, A1);
    CHECK (test::nonZeroPositions (out) == std::vector<size_t> { 0, 45, 300 });
}

TEST_CASE ("PDC : le retour d'effet est aligné avec le signal direct")
{
    EngineHarness h;
    h.engine.fxRack (0).setEntries ({ test::entry (std::make_shared<FakeEffect> (1.0f, 200)) });
    auto s = neutral();
    s.channels[0].fxDb[0] = 0.0f;
    h.engine.setState (s);
    h.settle();
    const auto out = h.impulse ({ 0 }, A1);
    CHECK (test::nonZeroPositions (out) == std::vector<size_t> { 200 });
    CHECK (out[200] == doctest::Approx (2.0f).epsilon (0.01));
}

TEST_CASE ("retour USB : son insert traite le signal et reste aligné avec les voies")
{
    EngineHarness h;
    h.engine.usbReturnRack().setEntries ({ test::entry (std::make_shared<FakeEffect> (0.5f, 100)) });
    h.engine.setState (neutral());
    h.settle();
    CHECK (h.engine.latency().total() == 100);
    for (const int strip : { 0, 7 })
    {
        CAPTURE (strip);
        const auto out = h.impulse ({ strip }, A1);
        CHECK (test::nonZeroPositions (out) == std::vector<size_t> { 100 });
        CHECK (out[100] == doctest::Approx (strip == 7 ? 0.5f : 1.0f).epsilon (0.001));
    }
}

TEST_CASE ("chaque bus d'effets a ses propres destinations")
{
    EngineHarness h;
    auto s = neutral();
    s.channels[0].fxDb = { kOffDb, 0.0f, 0.0f, kOffDb };
    h.strips[0].routes = {}; // seuls les retours arrivent aux bus
    for (const size_t f : { size_t { 1 }, size_t { 2 } })
    {
        s.fx[f].rack.slots = { SlotState {} };
        s.fx[f].routes = {};
        s.fx[f].routes[f == 1 ? A2 : B3] = true;
        h.engine.fxRack ((int) f).setEntries ({ test::entry (std::make_shared<FakeEffect> (f == 1 ? 1.0f : 0.5f)) });
    }
    h.engine.setState (s);
    h.setInput (0, 0.4f, 0.4f);
    h.settle();
    CHECK (h.last (A2) == doctest::Approx (0.4f).epsilon (0.01));
    CHECK (h.last (B3) == doctest::Approx (0.2f).epsilon (0.01));
    CHECK (std::abs (h.last (A1)) < 1e-4f);
}

TEST_CASE ("un bus d'effets coupé, vide ou en bypass ne double jamais le signal direct")
{
    EngineHarness h;
    auto e = test::entry (std::make_shared<FakeEffect> (1.0f));
    h.engine.fxRack (0).setEntries ({ e });
    auto s = neutral();
    s.channels[0].fxDb[0] = 0.0f;
    h.setInput (0, 0.25f, 0.25f);

    h.engine.setState (s);
    h.settle();
    CHECK (h.last (A1) == doctest::Approx (0.5f).epsilon (0.01));

    SUBCASE ("bus coupé") { s.fx[0].on = false; }
    SUBCASE ("bypass global") { s.rackBypass = true; }
    SUBCASE ("bypass du rack") { s.fx[0].rack.bypass = true; }
    SUBCASE ("seul slot en bypass") { s.fx[0].rack.slots[0].bypass = true; e.slot->setBypass (true); }
    SUBCASE ("rack vidé") { h.engine.fxRack (0).setEntries ({}); }
    h.engine.setState (s);
    h.settle();
    CHECK (h.last (A1) == doctest::Approx (0.25f).epsilon (0.01));
}

TEST_CASE ("AUX pré-fader indépendant du fader et du mute, post-fader non")
{
    EngineHarness h;
    auto s = neutral();
    s.channels[0].auxDb = 0.0f;
    s.channels[0].auxPreFader = true;
    s.channels[1].auxDb = 0.0f;
    h.engine.setState (s);
    h.strips[0].gainDb = -20.0f;
    h.strips[1].gainDb = -20.0f;

    h.setInput (0, 0.5f, 0.5f);
    h.settle();
    CHECK (h.last (A3) == doctest::Approx (0.5f).epsilon (0.01));
    h.strips[0].mute = true;
    h.settle();
    CHECK (h.last (A3) == doctest::Approx (0.5f).epsilon (0.01));

    h.setInput (0, 0.0f, 0.0f);
    h.setInput (1, 0.5f, 0.5f);
    h.settle();
    CHECK (h.last (A3) == doctest::Approx (0.05f).epsilon (0.02));
    h.strips[1].mute = true;
    h.settle();
    CHECK (std::abs (h.last (A3)) < 1e-4f);
}

TEST_CASE ("insert post-fader : le plugin voit le niveau après fader, la sortie est inchangée")
{
    EngineHarness h;
    auto effect = std::make_shared<FakeEffect> (0.5f);
    h.engine.channelRack (0, ConsoleEngine::InsertPoint::postFader).setEntries ({ test::entry (effect) });
    h.engine.setState (neutral());
    h.strips[0].gainDb = -20.0f;
    h.setInput (0, 0.8f, 0.8f);
    h.settle();
    effect->peakSeen = 0.0f;
    h.settle (4);
    CHECK (effect->peakSeen == doctest::Approx (0.08f).epsilon (0.01));
    CHECK (h.last (A1) == doctest::Approx (0.04f).epsilon (0.01));

    h.strips[0].gainDb = kFaderMinDb; // fader au plancher : silence, sans division par zéro
    h.settle();
    CHECK (h.last (A1) == 0.0f);
}

TEST_CASE ("PFL : remplace l'écoute, sans toucher au mixage principal")
{
    EngineHarness h;
    auto s = neutral();
    s.channels[0].pfl = true;
    h.engine.setState (s);
    h.strips[0].mute = true;
    h.strips[1].routes[A2] = true;
    h.setInput (0, 0.3f, 0.3f);
    h.setInput (1, 0.1f, 0.1f);
    h.settle();
    CHECK (h.last (A2) == doctest::Approx (0.3f).epsilon (0.01));
    CHECK (h.last (A1) == doctest::Approx (0.1f).epsilon (0.01));

    s.channels[0].pfl = false;
    h.engine.setState (s);
    h.settle();
    CHECK (h.last (A2) == doctest::Approx (0.1f).epsilon (0.01));
}

TEST_CASE ("sélecteur LINE | USB : la voie stéréo prend le retour USB, sans doublon")
{
    EngineHarness h;
    auto s = neutral();
    h.setInput (6, 0.5f, 0.5f);  // LINE de la voie 9/10
    h.setInput (7, 0.2f, 0.2f);  // retour USB
    h.engine.setState (s);
    h.settle();
    CHECK (h.last (A1) == doctest::Approx (0.7f).epsilon (0.01));

    s.channels[7].usbInput = true;
    s.channels[7].gainDb = 6.0206f;
    h.engine.setState (s);
    h.settle();
    CHECK (h.last (A1) == doctest::Approx (0.4f).epsilon (0.01));
}

TEST_CASE ("invités : leur son entre dans la voie, avant ses réglages, et rien d'autre ne bouge")
{
    struct Guest final : IConsoleGuest
    {
        void prepare (double, int block) override { left.assign ((size_t) block, 0.4f); right.assign ((size_t) block, 0.2f); }
        void captureInput (int channel, const float* l, const float*, int) noexcept override { seen[(size_t) channel] = l[0]; }
        bool render (const GuestMix& mix) noexcept override
        {
            mix.add (destination, left.data(), right.data());
            for (int i = 0; cue && i < mix.numSamples; ++i)
                mix.cue[0][i] += 0.7f;
            return cue;
        }
        void captureChannel (int channel, const float* l, const float*, int) noexcept override { after[(size_t) channel] = l[0]; }
        void captureBuses (const BusBlock& b, int main) noexcept override { mainLevel = b.channels[(size_t) main][0][0]; }
        std::vector<float> left, right;
        std::array<float, spec::kNumChannels> seen {}, after {};
        float mainLevel = 0.0f;
        int destination = 7;
        bool cue = false;
    } guest;
    EngineHarness h (&guest);
    auto s = neutral();
    s.channels[7].gainDb = 6.0206f;
    h.engine.setState (s);
    h.setInput (6, 0.1f, 0.1f); // l'entrée de la voie 9/10 reste audible
    h.settle();
    CHECK (h.last (A1, 0) == doctest::Approx (1.0f).epsilon (0.01));
    CHECK (h.last (A1, 1) == doctest::Approx (0.6f).epsilon (0.01));
    CHECK (guest.seen[7] == doctest::Approx (0.1f)); // l'entrée captée est celle du monde extérieur
    CHECK (guest.after[7] == doctest::Approx (1.0f).epsilon (0.01));
    CHECK (guest.mainLevel == doctest::Approx (h.last (A1)).epsilon (0.01));

    h.strips[6].mute = true; // le mélangeur garde la main
    h.settle();
    CHECK (h.last (A1) == 0.0f);

    guest.destination = 0; // voie mono : somme des deux côtés
    h.settle();
    CHECK (h.last (A1, 0) == doctest::Approx (0.3f).epsilon (0.01));
    CHECK (h.last (A1, 1) == doctest::Approx (0.3f).epsilon (0.01));

    guest.destination = kUsbDestination;
    h.settle();
    CHECK (h.last (A1, 0) == doctest::Approx (0.4f).epsilon (0.01));

    h.strips[7].routes[A2] = true;
    guest.cue = true; // écoute au casque
    h.settle();
    CHECK (h.last (A2) == doctest::Approx (0.7f).epsilon (0.01));
    guest.cue = false;
    h.settle();
    CHECK (h.last (A2) == doctest::Approx (0.4f).epsilon (0.01));

    guest.destination = 3;
    s.channels[3].strip = kUnassigned; // voie sans entrée : silence, pas de plantage
    h.engine.setState (s);
    h.settle();
    CHECK (h.last (A1) == 0.0f);
}

TEST_CASE ("changement de fréquence ou de taille de bloc : préparation puis reprise")
{
    EngineHarness h;
    auto effect = std::make_shared<FakeEffect> (0.5f);
    h.engine.masterRack().setEntries ({ test::entry (effect) });
    h.engine.setState (neutral());
    const int before = effect->prepared;

    std::array<std::array<std::vector<float>, 2>, 8> data;
    StripBlock sb;
    BusBlock bb;
    sb.numSamples = bb.numSamples = 1024;
    sb.sampleRate = bb.sampleRate = 96000.0;
    for (size_t s = 0; s < 8; ++s)
        for (size_t side = 0; side < 2; ++side)
        {
            data[s][side].assign (1024, 0.0f);
            sb.channels[s][side] = bb.channels[s][side] = data[s][side].data();
        }
    h.engine.processStrips (sb);
    h.engine.processBuses (bb);
    CHECK (effect->prepared == before);
    h.engine.service();
    CHECK (effect->prepared == before + 1);
    CHECK (h.engine.sampleRate() == 96000.0);
}

TEST_CASE ("les bus ne sont traités que si leurs strips l'ont été, sans préparation entre les deux")
{
    EngineHarness h;
    auto effect = std::make_shared<FakeEffect> (0.5f);
    h.engine.masterRack().setEntries ({ test::entry (effect) });
    h.engine.setState (neutral());

    std::array<std::array<std::vector<float>, 2>, 8> data;
    StripBlock sb;
    BusBlock bb;
    sb.numSamples = bb.numSamples = EngineHarness::kBlock;
    for (size_t s = 0; s < 8; ++s)
        for (size_t side = 0; side < 2; ++side)
        {
            data[s][side].assign ((size_t) EngineHarness::kBlock, 0.0f);
            sb.channels[s][side] = bb.channels[s][side] = data[s][side].data();
        }
    const auto strips = [&] (double rate) { sb.sampleRate = rate; h.engine.processStrips (sb); };
    const auto busesProcessed = [&] (double rate)
    {
        const int before = effect->calls;
        bb.sampleRate = rate;
        h.engine.processBuses (bb);
        return effect->calls > before;
    };

    strips (test::kRate);
    CHECK (busesProcessed (test::kRate));
    CHECK_FALSE (busesProcessed (test::kRate)); // strips déjà consommés

    // La fréquence change entre les deux appels : ces strips-là sont perdus.
    strips (test::kRate);
    CHECK_FALSE (busesProcessed (96000.0));
    CHECK_FALSE (busesProcessed (test::kRate));

    // Une préparation a lieu entre les deux appels.
    strips (96000.0);
    strips (test::kRate);
    h.engine.service();
    REQUIRE (h.engine.sampleRate() == 96000.0);
    CHECK_FALSE (busesProcessed (96000.0));
    strips (96000.0);
    CHECK (busesProcessed (96000.0));
}

TEST_CASE ("réglages et service pendant que l'audio tourne")
{
    EngineHarness h;
    std::atomic<bool> stop { false }, broken { false };
    h.setInput (0, 0.5f, 0.5f);
    std::thread audio ([&]
    {
        while (! stop)
        {
            h.runBlock();
            broken = broken || ! std::isfinite (h.last (A1));
        }
    });
    auto s = neutral();
    for (int i = 0; i < 2000; ++i)
    {
        s.channels[0].eqHighDb = (float) (i % 20) - 10.0f;
        s.channels[0].pfl = i % 5 == 0;
        s.channels[0].fxDb[0] = i % 2 == 0 ? 0.0f : kOffDb;
        h.engine.setState (s);
        h.engine.service();
    }
    stop = true;
    audio.join();
    CHECK_FALSE (broken);
}

TEST_SUITE_END();
