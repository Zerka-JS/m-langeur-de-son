#include "TestHelpers.h"

#include <doctest/doctest.h>

using namespace c1202;
using test::FakeEffect;

TEST_SUITE_BEGIN ("rack");

namespace
{
constexpr int kBlock = 128;

std::vector<float> run (Rack& rack, std::vector<float> left, int blocks)
{
    left.resize ((size_t) (kBlock * blocks), 0.0f);
    auto right = left;
    for (int b = 0; b < blocks; ++b)
    {
        float* stereo[2] { left.data() + b * kBlock, right.data() + b * kBlock };
        rack.process (stereo, kBlock);
    }
    return left;
}

float settledGain (Rack& rack)
{
    return run (rack, std::vector<float> (kBlock * 40, 1.0f), 40).back();
}
} // namespace

TEST_CASE ("série puis parallèle : gains et latences")
{
    Rack rack;
    rack.setEntries ({ test::entry (std::make_shared<FakeEffect> (0.5f, 10)),
                       test::entry (std::make_shared<FakeEffect> (1.0f, 100)),
                       test::entry (std::make_shared<FakeEffect> (3.0f, 30), true) });
    rack.prepare (test::kRate, kBlock);
    CHECK (rack.latencySamples() == 110);

    // 0,5 × moyenne (1 ; 3) = 1. Les deux branches, de latences différentes, retombent ensemble.
    const auto out = run (rack, { 1.0f }, 8);
    CHECK (test::nonZeroPositions (out) == std::vector<size_t> { 110 });
    CHECK (out[110] == doctest::Approx (1.0f));
}

TEST_CASE ("dry/wet aligné en latence, sans filtrage en peigne")
{
    auto e = test::entry (std::make_shared<FakeEffect> (1.0f, 64));
    e.slot->setWet (0.5f);
    Rack rack;
    rack.setEntries ({ e });
    rack.prepare (test::kRate, kBlock);
    const auto out = run (rack, { 1.0f }, 4);
    CHECK (test::nonZeroPositions (out) == std::vector<size_t> { 64 });
    CHECK (out[64] == doctest::Approx (1.0f));
}

TEST_CASE ("bypass : signal d'origine, même latence, et le plugin n'est plus appelé")
{
    auto effect = std::make_shared<FakeEffect> (0.25f, 32);
    auto e = test::entry (effect);
    Rack rack;
    rack.setEntries ({ e });
    rack.prepare (test::kRate, kBlock);
    CHECK (settledGain (rack) == doctest::Approx (0.25f));

    e.slot->setBypass (true);
    CHECK (settledGain (rack) == doctest::Approx (1.0f));
    const int calls = effect->calls;
    run (rack, {}, 4);
    CHECK (effect->calls == calls);
    CHECK (rack.latencySamples() == 32);

    e.slot->setBypass (false);
    rack.setBypass (true);
    CHECK (settledGain (rack) == doctest::Approx (1.0f));
}

TEST_CASE ("un plugin qui produit des NaN est isolé, puis réactivable")
{
    auto effect = std::make_shared<FakeEffect> (0.5f);
    auto e = test::entry (effect);
    Rack rack;
    rack.setEntries ({ e });
    rack.prepare (test::kRate, kBlock);
    effect->produceNaN = true;
    for (const float x : run (rack, std::vector<float> (kBlock * 4, 1.0f), 4))
        REQUIRE (std::isfinite (x));
    CHECK (e.slot->fault() == SlotFault::invalidOutput);

    effect->produceNaN = false;
    e.slot->setBypass (false);
    CHECK (e.slot->fault() == SlotFault::none);
    CHECK (settledGain (rack) == doctest::Approx (0.5f));
}

TEST_CASE ("un plugin trop gourmand est mis hors circuit après une seconde d'audio")
{
    auto effect = std::make_shared<FakeEffect> (0.5f);
    effect->burnSeconds = 0.004; // pour un bloc qui dure 2,7 ms
    auto e = test::entry (effect);
    e.slot->setCpuLimit (0.9f);
    Rack rack;
    rack.setEntries ({ e });
    rack.prepare (test::kRate, kBlock);
    run (rack, {}, 200); // 0,53 s
    CHECK (e.slot->fault() == SlotFault::none);
    CHECK (e.slot->cpuLoad() > 1.0f);
    run (rack, {}, 400);
    CHECK (e.slot->fault() == SlotFault::cpuOverload);
}

TEST_CASE ("un changement de latence du plugin est pris en compte")
{
    auto effect = std::make_shared<FakeEffect> (1.0f, 0);
    Rack rack;
    rack.setEntries ({ test::entry (effect) });
    rack.prepare (test::kRate, kBlock);
    effect->latency = 77;
    rack.service();
    CHECK (rack.latencySamples() == 77);
}

TEST_CASE ("rack vide : signal intact, latence nulle")
{
    Rack rack;
    rack.prepare (test::kRate, kBlock);
    CHECK (settledGain (rack) == 1.0f);
    CHECK (rack.isEmpty());
    CHECK (rack.latencySamples() == 0);
}

TEST_CASE ("modifier la chaîne pendant que l'audio tourne")
{
    Rack rack;
    rack.prepare (test::kRate, kBlock);
    std::atomic<bool> stop { false }, broken { false };
    std::thread audio ([&]
    {
        std::vector<float> l (kBlock), r (kBlock);
        float* stereo[2] { l.data(), r.data() };
        while (! stop)
        {
            std::fill (l.begin(), l.end(), 1.0f);
            std::fill (r.begin(), r.end(), 1.0f);
            rack.process (stereo, kBlock);
            for (const float x : l)
                if (! std::isfinite (x) || std::abs (x) > 1.01f)
                    broken = true;
        }
    });

    std::vector<Rack::Entry> chain;
    for (int i = 0; i < 1500; ++i)
    {
        if (chain.size() < 4)
            chain.push_back (test::entry (std::make_shared<FakeEffect> (1.0f, i % 50), i % 3 == 0));
        else
            chain.erase (chain.begin() + i % 4);
        rack.setEntries (chain);
        rack.setBypass (i % 7 == 0);
        rack.service();
    }
    stop = true;
    audio.join();
    CHECK_FALSE (broken);
}

TEST_SUITE_END();
