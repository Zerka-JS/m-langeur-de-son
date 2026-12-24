#include "TestHelpers.h"
#include "routing/RouterMixEngine.h"

#include <doctest/doctest.h>

using namespace c1202;

TEST_SUITE_BEGIN ("mix");

namespace
{
struct MixHarness
{
    static constexpr int kBlock = 1500; // volontairement plus grand que le découpage interne
    std::unique_ptr<RouterMixEngine> mix = std::make_unique<RouterMixEngine>();
    std::array<std::vector<float>, RouterMixEngine::kNumInputs> in;
    std::array<std::vector<float>, RouterMixEngine::kNumOutputs> out;

    MixHarness()
    {
        for (auto& c : in) c.assign (kBlock, 0.0f);
        for (auto& c : out) c.assign (kBlock, -1.0f);
    }
    void input (int strip, float value)
    {
        for (int side = 0; side < 2; ++side)
            std::fill (in[(size_t) (strip * 2 + side)].begin(), in[(size_t) (strip * 2 + side)].end(), value);
    }
    void run (int blocks = 4)
    {
        std::array<const float*, RouterMixEngine::kNumInputs> i;
        std::array<float*, RouterMixEngine::kNumOutputs> o;
        for (size_t k = 0; k < i.size(); ++k) i[k] = in[k].data();
        for (size_t k = 0; k < o.size(); ++k) o[k] = out[k].data();
        i[15] = nullptr; // un port débranché ne doit rien casser
        o[15] = nullptr;
        for (int b = 0; b < blocks; ++b)
            mix->process (i.data(), o.data(), kBlock, test::kRate);
    }
    float bus (int b) const { return out[(size_t) b * 2].back(); }
};
} // namespace

TEST_CASE ("matrice, gains, mute et solo")
{
    MixHarness h;
    h.input (0, 0.5f);
    h.input (5, 0.25f);
    h.mix->edit ([] (RouterParams& p)
    {
        p.strips[0].routes[A1] = p.strips[0].routes[B2] = true;
        p.strips[5].routes[A1] = true;
    });
    h.run();
    CHECK (h.bus (A1) == doctest::Approx (0.75f));
    CHECK (h.bus (B2) == doctest::Approx (0.5f));
    CHECK (h.bus (A2) == 0.0f);

    h.mix->edit ([] (RouterParams& p) { p.strips[5].solo = true; });
    h.run();
    CHECK (h.bus (A1) == doctest::Approx (0.25f));

    h.mix->edit ([] (RouterParams& p) { p.strips[5].mute = true; });
    h.run();
    CHECK (h.bus (A1) == 0.0f);

    h.mix->edit ([] (RouterParams& p)
    {
        p.strips[5] = {};
        p.strips[0].gainDb = -6.0206f;
        p.buses[A1].gainDb = -6.0206f;
        p.buses[B2].mute = true;
    });
    h.run();
    CHECK (h.bus (A1) == doctest::Approx (0.125f).epsilon (0.001));
    CHECK (h.bus (B2) == 0.0f);
}

TEST_CASE ("le bas du fader coupe vraiment")
{
    MixHarness h;
    h.input (1, 1.0f);
    h.mix->edit ([] (RouterParams& p) { p.strips[1].routes[A1] = true; p.strips[1].gainDb = kFaderMinDb; });
    h.run();
    CHECK (h.bus (A1) == 0.0f);
}

TEST_CASE ("les niveaux rendent la crête depuis la dernière lecture")
{
    MixHarness h;
    h.input (2, 0.8f);
    h.mix->edit ([] (RouterParams& p) { p.strips[2].routes[B1] = true; });
    h.run();
    auto levels = h.mix->readLevels();
    CHECK (levels.strips[2].left == doctest::Approx (0.8f));
    CHECK (levels.buses[B1].right == doctest::Approx (0.8f));
    CHECK (h.mix->readLevels().strips[2].left == 0.0f);
}

TEST_SUITE_END();
