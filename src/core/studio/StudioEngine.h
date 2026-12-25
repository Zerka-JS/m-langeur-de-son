// Lecture et enregistrement multipistes. C'est un invité de la console : chaque piste sort dans la voie
// de son choix, et peut enregistrer une voie ou un bus.
#pragma once

#include "StudioProject.h"
#include "core/dsp/DspPrimitives.h"
#include "core/dsp/SincReader.h"
#include "core/media/DiskRecorder.h"
#include "core/util/RealtimeSwap.h"

#include <chrono>
#include <memory>
#include <utility>

namespace c1202
{
// Le projet, prêt à jouer : reconstruit à chaque modification et échangé d'un bloc à l'autre.
struct StudioPlan
{
    struct Clip
    {
        std::shared_ptr<const AudioData> audio;
        double start = 0.0, offset = 0.0, length = 0.0, fadeIn = 0.0, fadeOut = 0.0;
        float gain = 1.0f;
    };
    struct Track
    {
        int slot = 0, output = kUsbDestination;
        float gain = 1.0f, left = 1.0f, right = 1.0f, highDb = 0.0f, midDb = 0.0f, lowDb = 0.0f;
        bool audible = true;
        std::vector<Clip> clips;
        std::vector<AutomationPoint> curve;
    };
    std::vector<Track> tracks;
    double beat = 0.5;
    int beatsPerBar = 4;
    bool metronome = false, looping = false;
    double loopStart = 0.0, loopEnd = 0.0;
};

// Une prise en cours : une ou plusieurs pistes, écrites sur disque au fil de l'eau.
struct RecordingSession
{
    struct Take
    {
        std::uint64_t track = 0;
        RecordSource source;
        std::unique_ptr<DiskRecorder> recorder;
    };
    std::vector<Take> takes;
    std::atomic<bool> started { false };
    std::atomic<double> start { 0.0 }; // place du premier échantillon sur la ligne de temps ; un peu avant 0 après un décompte
};

struct TransportStatus
{
    double position = 0.0; // secondes
    bool playing = false, recording = false, countingIn = false;
    std::uint32_t commandsDone = 0;
    std::int64_t stampNs = 0;

    double positionNow() const noexcept
    {
        const auto now = std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now().time_since_epoch()).count();
        return position + (playing && ! countingIn ? std::clamp ((double) (now - stampNs) * 1e-9, 0.0, 0.1) : 0.0);
    }
};

class StudioEngine final : public IConsoleGuest
{
public:
    StudioEngine();

    // --- Thread de messages ---
    void publish (std::unique_ptr<StudioPlan> p) { plan.publish (std::move (p)); }
    void play (double countInSeconds = 0.0) { send ({ Order::play, countInSeconds }); }
    void stop() { send ({ Order::stop, 0.0 }); }
    void seek (double seconds) { send ({ Order::seek, seconds }); }
    // La session est rendue (use_count() == 1) quand l'audio ne l'utilise plus.
    void record (std::shared_ptr<RecordingSession>);
    std::uint32_t commandsSent() const noexcept { return sent; }
    TransportStatus status() { return shared.read(); }
    StereoLevel readTrackLevel (int slot) noexcept { return { meters[(size_t) slot][0].read(), meters[(size_t) slot][1].read() }; }
    void service();

    // --- IConsoleGuest ---
    void prepare (double sampleRate, int maxBlockSize) override;
    void beginBlock (int numSamples) noexcept override;
    void captureInput (int channel, const float* left, const float* right, int n) noexcept override { capture (RecordSource::Kind::input, channel, left, right, n); }
    bool render (const GuestMix&) noexcept override;
    void captureChannel (int channel, const float* left, const float* right, int n) noexcept override { capture (RecordSource::Kind::channel, channel, left, right, n); }
    void captureBuses (const BusBlock&, int mainBus) noexcept override;

private:
    struct Order
    {
        enum Type { play, stop, seek };
        Type type = stop;
        double value = 0.0;
    };
    struct Reel { std::shared_ptr<RecordingSession> session; };
    struct Channel // état audio d'une piste, conservé d'un plan à l'autre
    {
        dsp::Smoothed gain, left, right;
        std::array<dsp::Biquad, 2> high, mid, low;
        std::array<float, 3> applied {}; // gains d'égaliseur chargés dans les filtres
    };

    void send (Order o) { if (orders.push (o)) ++sent; }
    void capture (RecordSource::Kind, int index, const float* left, const float* right, int n) noexcept;
    void renderSpan (const StudioPlan&, const GuestMix&) noexcept; // à partir de `position`
    void addClip (const StudioPlan::Clip&, int numSamples) noexcept;
    void equalise (Channel&, const StudioPlan::Track&, int numSamples) noexcept;
    void click (const StudioPlan&, const GuestMix&, std::int64_t from) noexcept;
    std::int64_t toSamples (double seconds) const noexcept { return (std::int64_t) std::llround (seconds * rate); }

    RealtimeSwap<StudioPlan> plan;
    RealtimeSwap<Reel> reel;
    SpscQueue<Order> orders { 256 };
    TripleBuffer<TransportStatus> shared;
    std::uint32_t sent = 0; // thread de messages
    std::array<std::array<dsp::PeakMeter, 2>, kMaxStudioTracks> meters;

    // Thread audio
    const dsp::SincReader& reader = dsp::SincReader::shared();
    std::array<Channel, kMaxStudioTracks> channels;
    std::array<std::vector<float>, 2> buffer;
    std::vector<float> envelope;
    double rate = 48000.0;
    std::int64_t position = 0, countIn = 0; // échantillons ; countIn : reste du décompte
    std::int64_t clickAge = -1;             // depuis le début du dernier « tic », -1 : aucun
    bool clickAccent = false;
    std::uint32_t done = 0;
    bool playing = false, stopping = false;
    bool fresh = true; // départ ou déplacement : les niveaux se posent d'un coup, sans glisser
    float fade = 0.0f; // départ, arrêt et déplacement sans claquement
    std::optional<std::int64_t> pendingSeek;
    const StudioPlan* current = nullptr;    // valable pendant un bloc
    RecordingSession* session = nullptr;    // idem ; nul si ce bloc ne s'enregistre pas
};
} // namespace c1202
