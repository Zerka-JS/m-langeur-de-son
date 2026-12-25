#include "DjEngine.h"

#include <utility>

namespace c1202
{
namespace
{
constexpr double kJumpFade    = 0.005; // raccord d'un saut ou d'une boucle
constexpr double kHandSeconds = 0.02;  // retard de la lecture sur la main : assez court pour scratcher
constexpr double kMaxHandSpeed = 12.0;

// Coefficient d'un lissage à un pôle.
double glide (double seconds, double rate) { return 1.0 - std::exp (-1.0 / (seconds * rate)); }

// Plein niveau des deux côtés au centre : un fondu ne creuse jamais le son.
float crossfaderGain (float towardsOther, bool sharp) noexcept
{
    if (sharp)
        return std::clamp ((1.0f - towardsOther) * 10.0f, 0.0f, 1.0f);
    return towardsOther <= 0.0f ? 1.0f : std::cos (std::min (1.0f, towardsOther) * dsp::kPi * 0.5f);
}
} // namespace

DjEngine::DjEngine()
{
    params.write ({});
    for (auto& d : decks)
        d.slot->setBypass (true);
}

// --- Thread de messages ---------------------------------------------------------------------
std::uint32_t DjEngine::load (int deck, std::shared_ptr<const AudioData> audio, double startSeconds)
{
    auto& d = decks[(size_t) deck];
    d.source.publish (std::make_unique<Source> (Source { std::move (audio), startSeconds, ++d.generation }));
    return d.generation;
}

void DjEngine::send (int deck, Command type, double a, double b)
{
    auto& d = decks[(size_t) deck];
    if (d.orders.push ({ type, a, b, d.generation }))
        ++d.sent;
}

void DjEngine::record (std::shared_ptr<DiskRecorder> recorder) { tape.publish (std::make_unique<Tape> (Tape { std::move (recorder) })); }

void DjEngine::service()
{
    for (auto& d : decks)
        d.source.collect();
    tape.collect();
}

void DjEngine::prepare (double sampleRate, int maxBlockSize)
{
    rate = sampleRate;
    for (auto& d : decks)
    {
        for (auto* s : { &d.trim, &d.low, &d.mid, &d.high, &d.filter, &d.output })
            s->prepare (rate);
        d.audible.prepare (rate, 0.002); // court : l'attaque d'une grosse caisse doit rester entière
        for (size_t side = 0; side < 2; ++side)
        {
            d.isolator[side].prepare (rate);
            d.lowPass[side].reset();
            d.highPass[side].reset();
            d.buffer[side].assign ((size_t) maxBlockSize, 0.0f);
        }
        d.slot->prepare (rate, maxBlockSize);
        d.tailLeft = 0;
    }
}

// --- Thread audio ---------------------------------------------------------------------------
void DjEngine::jump (Deck& d, double position) noexcept
{
    if (d.speed != 0.0)
    {
        d.tail      = d.position;
        d.tailSpeed = d.speed;
        d.tailGain  = d.audible.value();
        d.tailLeft  = (int) (kJumpFade * rate);
    }
    d.position = position;
}

// Arrêt net : la position ne bouge plus, le repère reste à l'échantillon près.
void DjEngine::halt (Deck& d) noexcept
{
    jump (d, d.position);
    d.playing = d.recovering = false;
    d.speed = 0.0;
    d.audible.snap (0.0f);
}

const DjEngine::Source* DjEngine::adopt (Deck& d) noexcept
{
    const auto* source = d.source.acquire();
    if (source != nullptr && source->generation != d.current)
    {
        d.current  = source->generation;
        d.position = source->audio != nullptr ? std::clamp (source->start * source->audio->sampleRate, 0.0, (double) source->audio->length()) : 0.0;
        d.speed    = 0.0;
        d.tailLeft = 0;
        d.playing = d.looping = d.touched = d.recovering = false;
        d.audible.snap (0.0f);
    }
    return source != nullptr && source->audio != nullptr ? source : nullptr;
}

void DjEngine::obey (Deck& d, const Source& source, const Order& order) noexcept
{
    const double fileRate = source.audio->sampleRate, last = (double) source.audio->length();
    const double a = std::clamp (order.a * fileRate, 0.0, last);
    switch (order.type)
    {
        case Command::play:
            d.playing = d.position < last;
            break;
        case Command::stop:
            d.playing = false;
            if (! d.touched)
                halt (d);
            break;
        case Command::seek:
            jump (d, a);
            break;
        case Command::loop:
            d.loopStart = a;
            d.loopEnd   = std::clamp (order.b * fileRate, 0.0, last);
            d.looping   = d.loopEnd > d.loopStart + 32.0;
            if (d.looping && d.position >= d.loopEnd) // boucle posée juste derrière la tête de lecture
                jump (d, d.loopStart + std::fmod (d.position - d.loopStart, d.loopEnd - d.loopStart));
            break;
        case Command::endLoop:
            d.looping = false;
            break;
        case Command::touch:
            d.touched = true;
            d.hand    = d.position;
            break;
        case Command::drag:
            d.hand = a;
            break;
        case Command::release:
            d.touched    = false;
            d.recovering = true;
            if (! d.playing)
                halt (d);
            break;
    }
}

void DjEngine::play (Deck& d, const AudioData& audio, double speed, int n) noexcept
{
    const double step = audio.sampleRate / rate, last = (double) audio.length();
    const double soft = glide (0.004, rate), slow = glide (0.03, rate);
    const auto fadeLength = (float) std::max (1.0, kJumpFade * rate);

    for (int i = 0; i < n; ++i)
    {
        if (d.touched)
        {
            const double wanted = std::clamp ((d.hand - d.position) / (audio.sampleRate * kHandSeconds), -kMaxHandSpeed, kMaxHandSpeed);
            d.speed += (wanted - d.speed) * soft;
            d.audible.setTarget ((float) std::min (1.0, std::abs (d.speed) * 20.0)); // disque immobile : silence
        }
        else if (d.playing)
        {
            // Au départ, la vitesse est là tout de suite ; après un scratch, le disque est relancé.
            if (d.speed == 0.0 && ! d.recovering)
                d.speed = speed;
            d.speed += (speed - d.speed) * (d.recovering ? slow : soft);
            if (std::abs (d.speed - speed) < 1.0e-7)
                d.speed = speed;
            d.recovering = d.recovering && std::abs (d.speed - speed) > 0.01;
            d.audible.setTarget (1.0f);
        }

        const float gain = d.audible.next();
        float left = 0.0f, right = 0.0f;
        if (gain > 0.0f && d.speed != 0.0)
            reader.read (audio, d.position, left, right);
        left *= gain;
        right *= gain;
        if (d.tailLeft > 0)
        {
            float oldLeft = 0.0f, oldRight = 0.0f;
            reader.read (audio, d.tail, oldLeft, oldRight);
            const float k = (float) d.tailLeft-- / fadeLength;
            left  += (oldLeft * d.tailGain - left) * k;
            right += (oldRight * d.tailGain - right) * k;
            d.tail += d.tailSpeed * step;
        }
        d.buffer[0][(size_t) i] = left;
        d.buffer[1][(size_t) i] = right;

        const double before = d.position;
        d.position = std::clamp (d.position + d.speed * step, 0.0, last);
        if (d.looping && ! d.touched && before < d.loopEnd && d.position >= d.loopEnd)
            jump (d, d.position - (d.loopEnd - d.loopStart));
        if (d.playing && ! d.touched && d.position >= last)
            halt (d); // fin du morceau
    }
}

void DjEngine::shape (Deck& d, const DeckParams& p, int n) noexcept
{
    d.trim.setTarget (p.trim);
    d.low.setTarget (p.low);
    d.mid.setTarget (p.mid);
    d.high.setTarget (p.high);
    d.filter.setTarget (p.filter);

    float lowG = 0.0f, highG = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const auto k = (size_t) i;
        const float trim = d.trim.next(), low = d.low.next(), mid = d.mid.next(), high = d.high.next(), f = d.filter.next();
        if (i % 16 == 0) // le balayage suit une échelle musicale : 20 kHz à 120 Hz, et 20 Hz à 6 kHz
        {
            lowG  = dsp::SweepFilter::coefficient (rate, 20000.0f * std::pow (120.0f / 20000.0f, std::max (0.0f, -f)));
            highG = dsp::SweepFilter::coefficient (rate, 20.0f * std::pow (6000.0f / 20.0f, std::max (0.0f, f)));
        }
        const float amount = std::min (1.0f, std::abs (f) * 30.0f); // au centre, aucun filtre dans le trajet
        for (size_t side = 0; side < 2; ++side)
        {
            float& x = d.buffer[side][k];
            x = d.isolator[side].process (x * trim, low, mid, high);
            const float swept = d.highPass[side].process (d.lowPass[side].process (x, lowG, false), highG, true);
            x += (swept - x) * amount;
        }
    }
}

bool DjEngine::render (const GuestMix& mix) noexcept
{
    const auto& p = params.read();
    const int n = mix.numSamples;
    bool cue = false;
    for (size_t i = 0; i < decks.size(); ++i)
    {
        auto& d = decks[i];
        const auto& wanted = p.decks[i];
        const auto* source = adopt (d);
        for (Order order; d.orders.pop (order); ++d.done)
        {
            if (order.generation != d.current) // morceau publié à l'instant, son ordre juste derrière
                source = adopt (d);
            if (source != nullptr && order.generation == d.current) // un ordre donné au morceau précédent ne compte plus
                obey (d, *source, order);
        }
        const bool loaded = source != nullptr;
        if (loaded)
            play (d, *source->audio, wanted.speed, n);
        else
            for (auto& side : d.buffer)
                std::fill_n (side.data(), n, 0.0f);
        shape (d, wanted, n);
        float* stereo[2] { d.buffer[0].data(), d.buffer[1].data() };
        d.slot->process (stereo, n); // tourne aussi à vide : l'écho d'un morceau retiré s'éteint seul
        d.meter.push (stereo[0], n);
        d.meter.push (stereo[1], n);

        if (wanted.cue)
        {
            cue = true;
            for (size_t side = 0; side < 2; ++side)
                for (int s = 0; s < n; ++s)
                    mix.cue[side][s] += stereo[side][s];
        }
        d.output.setTarget (wanted.volume * crossfaderGain (i == 0 ? p.crossfader : -p.crossfader, p.sharpCrossfader));
        for (int s = 0; s < n; ++s)
        {
            const float g = d.output.next();
            stereo[0][s] *= g;
            stereo[1][s] *= g;
        }
        mix.add (wanted.destination, stereo[0], stereo[1]);

        DeckStatus status;
        status.generation   = d.current;
        status.commandsDone = d.done;
        status.position     = loaded ? d.position / source->audio->sampleRate : 0.0;
        status.speed        = d.speed;
        status.playing      = d.playing;
        status.looping      = d.looping;
        status.stampNs      = std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now().time_since_epoch()).count();
        d.status.write (status);
    }
    return cue;
}

void DjEngine::captureBuses (const BusBlock& block, int mainBus) noexcept
{
    if (const auto* t = tape.acquire(); t != nullptr && t->recorder != nullptr)
        t->recorder->push (block.channels[(size_t) mainBus][0], block.channels[(size_t) mainBus][1], block.numSamples);
}
} // namespace c1202
