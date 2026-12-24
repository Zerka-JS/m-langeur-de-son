#include "StudioEngine.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace c1202
{
namespace
{
constexpr double kFadeIn = 0.001, kFadeOut = 0.005;
constexpr double kClickSeconds = 0.03;
const StudioPlan kEmpty;
} // namespace

StudioEngine::StudioEngine() { shared.write ({}); }

// --- Thread de messages ---------------------------------------------------------------------
void StudioEngine::record (std::shared_ptr<RecordingSession> next) { reel.publish (std::make_unique<Reel> (Reel { std::move (next) })); }

void StudioEngine::service()
{
    plan.collect();
    reel.collect();
}

void StudioEngine::prepare (double sampleRate, int maxBlockSize)
{
    position = (std::int64_t) std::llround ((double) position / rate * sampleRate);
    countIn  = 0;
    rate     = sampleRate;
    for (auto& c : channels)
    {
        for (auto* s : { &c.gain, &c.left, &c.right })
            s->prepare (rate);
        for (size_t side = 0; side < 2; ++side)
            for (auto* f : { &c.high[side], &c.mid[side], &c.low[side] })
                f->reset();
        c.applied.fill (1000.0f); // force le calcul des filtres au premier bloc
    }
    for (auto& side : buffer)
        side.assign ((size_t) maxBlockSize, 0.0f);
    envelope.assign ((size_t) maxBlockSize, 0.0f);
    fade     = 0.0f;
    clickAge = -1;
}

// --- Thread audio ---------------------------------------------------------------------------
void StudioEngine::beginBlock (int numSamples) noexcept
{
    current = plan.acquire();
    const auto* loaded = reel.acquire();

    for (Order o; orders.pop (o); ++done)
        switch (o.type)
        {
            case Order::play:
                if (! playing)
                {
                    playing  = true;
                    fade     = position == 0 ? 1.0f : 0.0f;
                    countIn  = toSamples (o.value);
                    clickAge = -1;
                    fresh    = true;
                }
                stopping = false;
                break;
            case Order::stop:
                stopping = playing;
                break;
            case Order::seek:
                pendingSeek = std::max<std::int64_t> (0, toSamples (o.value));
                break;
        }
    if (! playing && pendingSeek)
        position = *std::exchange (pendingSeek, std::nullopt);

    // Toutes les prises commencent au même bloc, donc au même échantillon. Si le décompte finit en
    // cours de bloc, elles débordent un peu avant le départ : le clip sera rogné d'autant.
    session = loaded != nullptr && playing && ! stopping && ! pendingSeek && countIn < numSamples ? loaded->session.get() : nullptr;
    if (session != nullptr && ! session->started.load (std::memory_order_relaxed))
    {
        session->start.store ((double) (position - countIn) / rate, std::memory_order_relaxed);
        session->started.store (true, std::memory_order_release);
    }
}

void StudioEngine::capture (RecordSource::Kind kind, int index, const float* left, const float* right, int n) noexcept
{
    if (session == nullptr)
        return;
    for (auto& take : session->takes)
        if (take.source.kind == kind && take.source.index == index)
            take.recorder->push (left, right, n);
}

void StudioEngine::captureBuses (const BusBlock& block, int) noexcept
{
    for (int b = 0; b < kNumBuses; ++b)
        capture (RecordSource::Kind::bus, b, block.channels[(size_t) b][0], block.channels[(size_t) b][1], block.numSamples);
    session = nullptr;
}

bool StudioEngine::render (const GuestMix& mix) noexcept
{
    const auto& p = current != nullptr ? *current : kEmpty;
    const int n = mix.numSamples;
    const auto part = [&mix] (int offset, int length) // le même mélange, à partir d'un échantillon donné
    {
        auto m = mix;
        m.numSamples = length;
        for (auto& t : m.targets)
            for (auto& side : t.audio)
                side = side != nullptr ? side + offset : nullptr;
        return m;
    };
    const auto rise = (float) (1.0 / std::max (1.0, kFadeIn * rate)), fall = (float) (1.0 / std::max (1.0, kFadeOut * rate));
    const auto loopStart = toSamples (p.loopStart), loopEnd = toSamples (p.loopEnd);

    for (int offset = 0; offset < n && playing;)
    {
        int span = n - offset;
        if (countIn > 0)
        {
            span = (int) std::min<std::int64_t> (span, countIn);
            click (p, part (offset, span), position - countIn);
            countIn -= span;
            offset += span;
            if (stopping)
                playing = stopping = false;
            continue;
        }
        const bool leaving = stopping || pendingSeek;
        if (leaving)
        {
            if (fade <= 0.0f)
            {
                playing  = ! std::exchange (stopping, false);
                position = std::exchange (pendingSeek, std::nullopt).value_or (position);
                fade     = position == 0 ? 1.0f : 0.0f; // le début du projet n'a rien à raccorder : attaque intacte
                fresh    = true;
                continue;
            }
            span = std::min (span, (int) std::ceil (fade / fall));
        }
        // On n'enregistre jamais en boucle : la prise recouvrirait son propre début.
        const bool looping = p.looping && loopEnd > loopStart + 64 && position < loopEnd && session == nullptr;
        if (looping)
            span = (int) std::min<std::int64_t> (span, loopEnd - position);

        for (int i = 0; i < span; ++i)
        {
            envelope[(size_t) i] = fade;
            fade = leaving ? std::max (0.0f, fade - fall) : std::min (1.0f, fade + rise);
        }
        renderSpan (p, part (offset, span));
        position += span;
        offset += span;
        if (looping && position >= loopEnd)
            position = loopStart;
    }

    TransportStatus status;
    status.position     = (double) position / rate;
    status.playing      = playing;
    status.recording    = session != nullptr;
    status.countingIn   = countIn > 0;
    status.commandsDone = done;
    status.stampNs      = std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now().time_since_epoch()).count();
    shared.write (status);
    return false;
}

void StudioEngine::renderSpan (const StudioPlan& p, const GuestMix& mix) noexcept
{
    const int n = mix.numSamples;
    for (const auto& track : p.tracks)
    {
        for (auto& side : buffer)
            std::fill_n (side.data(), n, 0.0f);
        for (const auto& clip : track.clips)
            addClip (clip, n);

        auto& c = channels[(size_t) track.slot];
        equalise (c, track, n);
        const auto glide = [this] (dsp::Smoothed& s, float target) { fresh ? s.snap (target) : s.setTarget (target); };
        glide (c.gain, track.audible ? track.gain : 0.0f);
        glide (c.left, track.left);
        glide (c.right, track.right);
        constexpr int kStep = 32; // l'automation est lue tous les 32 échantillons, en ligne droite entre deux
        const auto curveGain = [&] (int i) { return dbToGain (automationAt (track.curve, (double) (position + i) / rate), kFaderMinDb); };
        float now = track.curve.empty() ? 1.0f : curveGain (0);
        for (int from = 0; from < n; from += kStep)
        {
            const int count = std::min (kStep, n - from);
            const float slope = track.curve.empty() ? 0.0f : (curveGain (from + count) - now) / (float) count;
            for (int i = from; i < from + count; ++i, now += slope)
            {
                const auto k = (size_t) i;
                const float g = c.gain.next() * now * envelope[k];
                buffer[0][k] *= g * c.left.next();
                buffer[1][k] *= g * c.right.next();
            }
        }
        for (size_t side = 0; side < 2; ++side)
            meters[(size_t) track.slot][side].push (buffer[side].data(), n);
        mix.add (track.output, buffer[0].data(), buffer[1].data());
    }
    fresh = false;
    if (p.metronome || clickAge >= 0)
        click (p, mix, position);
}

void StudioEngine::addClip (const StudioPlan::Clip& clip, int n) noexcept
{
    const auto first = toSamples (clip.start), last = toSamples (clip.start + clip.length);
    const int from = (int) std::clamp<std::int64_t> (first - position, 0, n), to = (int) std::clamp<std::int64_t> (last - position, 0, n);
    if (from >= to)
        return;
    const auto& audio = *clip.audio;
    const double step = audio.sampleRate / rate;
    // Rang dans le fichier de l'instant zéro du projet : identique des deux côtés d'une coupe, qui reste
    // donc inaudible.
    const double origin = (clip.offset - clip.start) * audio.sampleRate;
    const bool sameRate = step == 1.0;
    const auto whole = (std::int64_t) std::llround (origin);
    const auto length = audio.length();
    const float* const l = audio.side (0);
    const float* const r = audio.side (1);
    const double fadeIn = clip.fadeIn * rate, fadeOut = clip.fadeOut * rate;

    for (int i = from; i < to; ++i)
    {
        const auto t = position + i;
        float left = 0.0f, right = 0.0f;
        if (sameRate)
        {
            if (const auto index = t + whole; index >= 0 && index < length)
            {
                left  = l[index];
                right = r[index];
            }
        }
        else
            reader.read (audio, (double) t * step + origin, left, right);

        float g = clip.gain;
        if (const auto in = (double) (t - first); in < fadeIn) // à puissance constante : deux fondus croisés ne creusent pas
            g *= std::sin ((float) (in / fadeIn) * dsp::kPi * 0.5f);
        if (const auto out = (double) (last - t); out < fadeOut)
            g *= std::sin ((float) (out / fadeOut) * dsp::kPi * 0.5f);
        buffer[0][(size_t) i] += left * g;
        buffer[1][(size_t) i] += right * g;
    }
}

void StudioEngine::equalise (Channel& c, const StudioPlan::Track& track, int n) noexcept
{
    const std::array<float, 3> wanted { track.highDb, track.midDb, track.lowDb };
    const float k = 1.0f - std::exp (-(float) n / (0.015f * (float) rate));
    for (size_t band = 0; band < 3; ++band)
    {
        float& now = c.applied[band];
        if (now != wanted[band])
        {
            const bool first = now > 500.0f;
            now = first || std::abs (now - wanted[band]) < 0.02f ? wanted[band] : now + (wanted[band] - now) * k;
            for (size_t side = 0; side < 2; ++side)
            {
                if (band == 0)      c.high[side].setHighShelf (rate, spec::kEqHighHz, now);
                else if (band == 1) c.mid[side].setPeak (rate, spec::kEqMidHz, now, spec::kEqMidQ);
                else                c.low[side].setLowShelf (rate, spec::kEqLowHz, now);
            }
        }
    }
    if (c.applied == std::array<float, 3> {}) // à plat : le fichier passe intact
        return;
    for (size_t side = 0; side < 2; ++side)
        for (int i = 0; i < n; ++i)
        {
            float& x = buffer[side][(size_t) i];
            x = c.low[side].process (c.mid[side].process (c.high[side].process (x)));
        }
}

void StudioEngine::click (const StudioPlan& p, const GuestMix& mix, std::int64_t from) noexcept
{
    const int n = mix.numSamples;
    const double beat = std::max (0.05, p.beat) * rate;
    const auto place = [beat] (std::int64_t b) { return (std::int64_t) std::llround ((double) b * beat); };
    auto next = (std::int64_t) std::floor ((double) from / beat);
    while (place (next) < from)
        ++next;
    const auto length = (std::int64_t) (kClickSeconds * rate);
    const bool wanted = p.metronome || countIn > 0;
    for (int i = 0; i < n; ++i)
    {
        if (wanted && place (next) == from + i)
        {
            clickAge    = 0;
            clickAccent = ((next % p.beatsPerBar) + p.beatsPerBar) % p.beatsPerBar == 0;
            ++next;
        }
        float x = 0.0f;
        if (clickAge >= 0)
        {
            const double t = (double) clickAge / rate;
            x = 0.35f * (float) (std::exp (-t * 140.0) * std::sin (2.0 * 3.141592653589793 * (clickAccent ? 1760.0 : 1175.0) * t));
            clickAge = clickAge + 1 >= length ? -1 : clickAge + 1;
        }
        buffer[0][(size_t) i] = buffer[1][(size_t) i] = x;
    }
    mix.add (kUsbDestination, buffer[0].data(), buffer[1].data());
}
} // namespace c1202
