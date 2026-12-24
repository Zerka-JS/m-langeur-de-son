#include "MultiFx.h"

#include <algorithm>
#include <cmath>

namespace c1202
{
namespace
{
enum Program
{
    hall1, hall2, room1, room2, plate1, plate2, spring, delay1,
    delay2, chorus1, chorus2, flanger, phaser, gatedReverb, flangerReverb, vocalEcho
};

constexpr float kMaxDelaySeconds = 1.0f;
constexpr float kTwoPi = 2.0f * dsp::kPi;

// Longueurs en échantillons à 44,1 kHz, mutuellement premières pour éviter les résonances.
constexpr std::array<int, 8> kCombLengths { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
constexpr std::array<int, 4> kAllPassLengths { 556, 441, 341, 225 };
constexpr int kStereoSpread = 23;
constexpr float kMaxTankSize = 1.5f;
} // namespace

// --- Tank -----------------------------------------------------------------------------------
void MultiFx::Tank::prepare (double sampleRate)
{
    rate = sampleRate;
    const double scale = sampleRate / 44100.0;
    for (size_t ch = 0; ch < 2; ++ch)
    {
        const int spread = ch == 0 ? 0 : kStereoSpread;
        for (size_t i = 0; i < 8; ++i)
            combs[ch][i].buffer.assign ((size_t) ((kCombLengths[i] + spread) * scale * kMaxTankSize) + 2, 0.0f);
        for (size_t i = 0; i < 4; ++i)
            allPasses[ch][i].buffer.assign ((size_t) ((kAllPassLengths[i] + spread) * scale) + 1, 0.0f);
    }
    configure (2.0f, 0.3f, 1.0f);
}

void MultiFx::Tank::reset() noexcept
{
    for (size_t ch = 0; ch < 2; ++ch)
    {
        for (auto& c : combs[ch]) { std::fill (c.buffer.begin(), c.buffer.end(), 0.0f); c.store = 0; c.pos = 0; }
        for (auto& a : allPasses[ch]) std::fill (a.buffer.begin(), a.buffer.end(), 0.0f);
    }
}

void MultiFx::Tank::configure (float decaySeconds, float damping, float size) noexcept
{
    damp = damping;
    const double scale = rate / 44100.0;
    double sum = 0.0;
    for (size_t ch = 0; ch < 2; ++ch)
        for (size_t i = 0; i < 8; ++i)
        {
            auto& c = combs[ch][i];
            const double wanted = (kCombLengths[i] + (ch == 0 ? 0 : kStereoSpread)) * scale * size;
            c.length = std::clamp<size_t> ((size_t) wanted, 1, c.buffer.size());
            c.pos %= c.length;
            // Gain par tour donnant -60 dB au bout de la durée voulue.
            c.feedback = (float) std::pow (10.0, -3.0 * (double) c.length / (rate * decaySeconds));
            sum += c.feedback;
        }
    // Plus la réverbe est longue, plus l'énergie s'accumule : on compense pour que PARAMETER change
    // la durée sans changer le niveau perçu.
    const double mean = sum / 16.0;
    level = (float) (5.0 * std::sqrt (1.0 - mean * mean));
}

void MultiFx::Tank::process (float& left, float& right) noexcept
{
    const float input = (left + right) * 0.015f;
    std::array<float, 2> out {};
    for (size_t ch = 0; ch < 2; ++ch)
    {
        for (auto& c : combs[ch])
        {
            const float y = c.buffer[c.pos];
            c.store = y * (1.0f - damp) + c.store * damp;
            c.buffer[c.pos] = input + c.store * c.feedback;
            if (++c.pos >= c.length) c.pos = 0;
            out[ch] += y;
        }
        for (auto& a : allPasses[ch])
        {
            const float delayed = a.buffer[a.pos];
            const float y = delayed - out[ch];
            a.buffer[a.pos] = out[ch] + delayed * 0.5f;
            if (++a.pos >= a.buffer.size()) a.pos = 0;
            out[ch] = y;
        }
    }
    left  = out[0] * level;
    right = out[1] * level;
}

float MultiFx::Line::read (float delaySamples) const noexcept
{
    const auto size = (float) buffer.size();
    const float d = std::clamp (delaySamples, 1.0f, size - 2.0f);
    float index = (float) pos - d;
    if (index < 0.0f) index += size;
    const auto i0 = (size_t) index % buffer.size();
    const auto i1 = (i0 + 1) % buffer.size();
    const float frac = index - std::floor (index);
    return buffer[i0] + (buffer[i1] - buffer[i0]) * frac;
}

// --- MultiFx --------------------------------------------------------------------------------
void MultiFx::setProgram (int p) noexcept { requestedProgram.store (std::clamp (p, 0, spec::kNumPrograms - 1)); }
void MultiFx::setParameter (float v) noexcept { requestedParameter.store (std::clamp (v, 0.0f, 1.0f)); }

std::string MultiFx::name() const { return spec::kProgramNames[(size_t) requestedProgram.load()]; }

void MultiFx::prepare (double sampleRate, int)
{
    rate = sampleRate;
    tank.prepare (sampleRate);
    for (auto& l : lines)
        l.prepare ((int) (sampleRate * kMaxDelaySeconds) + 1);
    fade.prepare (sampleRate, 0.02);
    delayTime.prepare (sampleRate, 0.15);
    fade.snap (1.0f);
    program = requestedProgram.load();
    applyProgram();
    delayTime.snap (delayTime.value());
}

void MultiFx::applyProgram() noexcept
{
    const float p = appliedParameter = requestedParameter.load (std::memory_order_relaxed);
    const auto seconds = [this] (float s) { return (float) (s * rate); };
    const auto lfo = [this] (float hz) { lfoIncrement = (float) (hz / rate); };

    switch (program)
    {
        case hall1:   tank.configure (1.5f + 4.0f * p, 0.35f, 1.45f); break;
        case hall2:   tank.configure (2.5f + 6.0f * p, 0.20f, 1.50f); break;
        case room1:   tank.configure (0.3f + 1.0f * p, 0.45f, 0.55f); break;
        case room2:   tank.configure (0.5f + 1.5f * p, 0.30f, 0.75f); break;
        case plate1:  tank.configure (0.8f + 2.5f * p, 0.05f, 0.90f); break;
        case plate2:  tank.configure (1.2f + 4.0f * p, 0.12f, 1.00f); break;
        case spring:  tank.configure (0.8f + 2.0f * p, 0.65f, 0.35f); break;
        case delay1:  delayTime.setTarget (seconds (0.05f + 0.65f * p)); feedback = 0.35f; break;
        case delay2:  delayTime.setTarget (seconds (0.05f + 0.45f * p)); feedback = 0.50f; break;
        case chorus1: lfo (0.3f + 1.2f * p); depth = seconds (0.0025f); feedback = 0.0f; break;
        case chorus2: lfo (0.6f + 2.4f * p); depth = seconds (0.0045f); feedback = 0.0f; break;
        case flanger: lfo (0.05f + 1.5f * p); depth = seconds (0.0025f); feedback = 0.65f; break;
        case phaser:  lfo (0.05f + 2.0f * p); feedback = 0.55f; break;
        case gatedReverb:
            tank.configure (3.0f, 0.15f, 1.0f);
            gateRelease = (float) std::exp (-1.0 / (rate * (0.05 + 0.35 * p)));
            break;
        case flangerReverb:
            lfo (0.15f); depth = seconds (0.0025f); feedback = 0.6f;
            tank.configure (1.0f + 4.0f * p, 0.25f, 1.2f);
            break;
        case vocalEcho:
            delayTime.setTarget (seconds (0.08f + 0.30f * p)); feedback = 0.30f;
            tank.configure (1.2f, 0.35f, 0.8f);
            break;
        default: break;
    }
}

void MultiFx::process (float* const* stereo, int numSamples) noexcept
{
    const int wanted = requestedProgram.load (std::memory_order_relaxed);
    if (wanted == program && requestedParameter.load (std::memory_order_relaxed) != appliedParameter)
        applyProgram();

    for (int i = 0; i < numSamples; ++i)
    {
        // Changement de programme : fondu de sortie, purge des mémoires, fondu d'entrée.
        fade.setTarget (wanted == program ? 1.0f : 0.0f);
        const float level = fade.next();
        if (wanted != program && level == 0.0f)
        {
            program = wanted;
            tank.reset();
            for (auto& l : lines) l.reset();
            phaserState = {};
            phaserFeedback = toneState = {};
            gateEnvelope = 0.0f;
            applyProgram();
        }

        // L'entrée suit le même fondu : sinon l'écho démarrerait au milieu d'une onde, sur un clic.
        stereo[0][i] *= level;
        stereo[1][i] *= level;
        processSample (stereo[0][i], stereo[1][i]);
        stereo[0][i] *= level;
        stereo[1][i] *= level;
    }
}

void MultiFx::processSample (float& left, float& right) noexcept
{
    lfoPhase += lfoIncrement;
    if (lfoPhase >= 1.0f) lfoPhase -= 1.0f;
    const float lfoL = 0.5f + 0.5f * std::sin (kTwoPi * lfoPhase);
    const float lfoR = 0.5f + 0.5f * std::sin (kTwoPi * (lfoPhase + 0.25f));

    const auto modulate = [&] (float base, float direct)
    {
        const float l = lines[0].read (base + depth * lfoL), r = lines[1].read (base + depth * lfoR);
        lines[0].write (left + l * feedback);
        lines[1].write (right + r * feedback);
        left  = left * direct + l;
        right = right * direct + r;
    };

    switch (program)
    {
        case delay1:
        {
            const float d = delayTime.next();
            const float l = lines[0].read (d), r = lines[1].read (d);
            lines[0].write (left + l * feedback);
            lines[1].write (right + r * feedback);
            left = l; right = r;
            break;
        }
        case delay2: // ping-pong
        {
            const float d = delayTime.next();
            const float l = lines[0].read (d), r = lines[1].read (d);
            lines[0].write ((left + right) * 0.5f + r * feedback);
            lines[1].write (l * 0.9f);
            left = l; right = r;
            break;
        }
        case chorus1:
        case chorus2:
            modulate ((float) rate * 0.012f, 0.0f);
            break;
        case flanger:
            modulate ((float) rate * 0.0008f, 0.7f);
            left *= 0.6f; right *= 0.6f;
            break;
        case phaser:
        {
            std::array<float*, 2> io { &left, &right };
            const std::array<float, 2> mod { lfoL, lfoR };
            for (size_t ch = 0; ch < 2; ++ch)
            {
                const float hz = 200.0f * std::pow (2.0f, mod[ch] * 3.5f);
                const float t = std::tan (dsp::kPi * std::min (hz / (float) rate, 0.45f));
                const float a = (t - 1.0f) / (t + 1.0f);
                float x = *io[ch] + phaserFeedback[ch] * feedback;
                for (auto& z : phaserState[ch])
                {
                    const float y = a * x + z;
                    z = x - a * y;
                    x = y;
                }
                phaserFeedback[ch] = x;
                *io[ch] = (*io[ch] + x) * 0.5f;
            }
            break;
        }
        case gatedReverb:
        {
            const float level = std::max (std::abs (left), std::abs (right));
            gateEnvelope = std::max (level, gateEnvelope * gateRelease);
            const float gate = std::min (1.0f, gateEnvelope * 20.0f);
            tank.process (left, right);
            left *= gate; right *= gate;
            break;
        }
        case flangerReverb:
            modulate ((float) rate * 0.0008f, 0.7f);
            left *= 0.6f; right *= 0.6f;
            tank.process (left, right);
            break;
        case vocalEcho:
        {
            const float d = delayTime.next();
            std::array<float, 2> echo { lines[0].read (d), lines[1].read (d * 1.02f) };
            for (size_t ch = 0; ch < 2; ++ch) // répétitions de plus en plus sourdes
                toneState[ch] += 0.35f * (echo[ch] - toneState[ch]);
            lines[0].write (left + toneState[0] * feedback);
            lines[1].write (right + toneState[1] * feedback);
            float l = left, r = right;
            tank.process (l, r);
            left  = toneState[0] * 0.8f + l * 0.5f;
            right = toneState[1] * 0.8f + r * 0.5f;
            break;
        }
        default:
            tank.process (left, right);
            break;
    }
}
} // namespace c1202
