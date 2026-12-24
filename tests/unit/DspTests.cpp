#include "TestHelpers.h"
#include "core/dsp/MultiFx.h"
#include "core/util/FaderTaper.h"
#include "core/util/Utf16.h"

#include <doctest/doctest.h>

using namespace c1202;

TEST_SUITE_BEGIN ("dsp");

namespace
{
// Gain en dB d'un filtre à une fréquence donnée, mesuré avec une sinusoïde.
float responseDb (dsp::Biquad filter, float hz)
{
    double in = 0, out = 0;
    for (int i = 0; i < 48000; ++i)
    {
        const auto x = (float) std::sin (2.0 * 3.141592653589793 * hz * i / test::kRate);
        const float y = filter.process (x);
        if (i > 24000)
        {
            in += x * x;
            out += y * y;
        }
    }
    return (float) (10.0 * std::log10 (out / in));
}
} // namespace

TEST_CASE ("la loi de fader est réversible et 0 dB tombe à 76 % de la course")
{
    CHECK (faderPositionToDb (0.0f) == kFaderMinDb);
    CHECK (faderPositionToDb (1.0f) == kFaderMaxDb);
    CHECK (faderDbToPosition (0.0f) == doctest::Approx (0.76f));
    for (float db = -60.0f; db <= 12.0f; db += 0.37f)
        CHECK (faderPositionToDb (faderDbToPosition (db)) == doctest::Approx (db).epsilon (0.001));
}

TEST_CASE ("l'égaliseur suit la fiche technique : 80 Hz, 1 kHz, 12 kHz, ±10 dB")
{
    dsp::Biquad low, mid, high, cut;
    low.setLowShelf (test::kRate, spec::kEqLowHz, 10.0f);
    mid.setPeak (test::kRate, spec::kEqMidHz, -10.0f, spec::kEqMidQ);
    high.setHighShelf (test::kRate, spec::kEqHighHz, 10.0f);
    cut.setHighPass (test::kRate, spec::kLowCutHz);

    CHECK (responseDb (low, 20.0f) == doctest::Approx (10.0f).epsilon (0.05));
    CHECK (responseDb (low, spec::kEqLowHz) == doctest::Approx (5.0f).epsilon (0.05));
    CHECK (std::abs (responseDb (low, 2000.0f)) < 0.1f);
    CHECK (responseDb (mid, spec::kEqMidHz) == doctest::Approx (-10.0f).epsilon (0.02));
    CHECK (responseDb (high, spec::kEqHighHz) == doctest::Approx (5.0f).epsilon (0.05));
    CHECK (responseDb (high, 22000.0f) > 9.0f);
    CHECK (responseDb (cut, spec::kLowCutHz) == doctest::Approx (-3.0f).epsilon (0.05));
    CHECK (responseDb (cut, 20.0f) < -20.0f);
}

TEST_CASE ("la ligne à retard retarde exactement")
{
    dsp::DelayLine d;
    d.prepare (100);
    std::vector<float> x (256, 0.0f);
    x[0] = 1.0f;
    d.process (x.data(), 256, 100);
    CHECK (test::nonZeroPositions (x) == std::vector<size_t> { 100 });
}

TEST_CASE ("les 16 programmes produisent un signal borné, puis s'éteignent")
{
    for (int program = 0; program < spec::kNumPrograms; ++program)
        for (const float parameter : { 0.0f, 1.0f })
        {
            CAPTURE (program);
            CAPTURE (parameter);
            MultiFx fx;
            fx.setProgram (program);
            fx.setParameter (parameter);
            fx.prepare (test::kRate, 480);

            std::vector<float> l (480), r (480);
            float* stereo[2] { l.data(), r.data() };
            float peak = 0.0f, tail = 0.0f;
            constexpr int kBlocks = 600; // 6 s, dont 0,5 s de signal
            bool finite = true;
            for (int b = 0; b < kBlocks; ++b)
            {
                for (size_t i = 0; i < 480; ++i)
                    l[i] = r[i] = b < 50 ? 0.5f * std::sin ((float) i * 0.0785398f) : 0.0f;
                fx.process (stereo, 480);
                for (size_t i = 0; i < 480; ++i)
                {
                    finite = finite && std::isfinite (l[i]) && std::isfinite (r[i]);
                    peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
                    if (b == kBlocks - 1)
                        tail = std::max ({ tail, std::abs (l[i]), std::abs (r[i]) });
                }
            }
            CHECK (finite);
            CHECK (peak > 0.02f);
            CHECK (peak < 2.0f);
            CHECK (tail < peak * 0.05f);
        }
}

TEST_CASE ("changer de programme en cours de route ne produit pas de saut")
{
    MultiFx fx;
    fx.setProgram (7);
    fx.prepare (test::kRate, 64);
    std::vector<float> l (64), r (64);
    float* stereo[2] { l.data(), r.data() };
    float previous = 0.0f, biggestStep = 0.0f;
    for (int b = 0; b < 3000; ++b)
    {
        if (b % 200 == 0)
            fx.setProgram ((b / 200) % spec::kNumPrograms);
        for (size_t i = 0; i < 64; ++i)
            l[i] = r[i] = 0.5f * std::sin ((float) (b * 64 + (int) i) * 0.02f);
        fx.process (stereo, 64);
        for (const float x : l)
        {
            biggestStep = std::max (biggestStep, std::abs (x - previous));
            previous = x;
        }
    }
    CHECK (biggestStep < 0.12f);
}

TEST_CASE ("les conversions UTF-16 couvrent accents et caractères rares")
{
    const std::string text = "Périphérique – 高音質 🎚";
    CHECK (utf16ToUtf8 (utf8ToUtf16 (text)) == text);
    CHECK (utf8ToUtf16 ("\xFF").size() == 1);
    CHECK (utf8ToUtf16 ("\xE9").size() == 1); // séquence tronquée
}

TEST_SUITE_END();
