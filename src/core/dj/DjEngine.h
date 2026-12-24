// Deux platines et leur table : lecture à vitesse variable, scratch, boucles, égaliseur isolateur,
// filtre, effet, volume et crossfader. C'est un invité de la console : chaque platine sort dans la voie
// de son choix.
#pragma once

#include "core/dsp/ConsoleGuest.h"
#include "core/dsp/DspPrimitives.h"
#include "core/dsp/MultiFx.h"
#include "core/dsp/SincReader.h"
#include "core/media/DiskRecorder.h"
#include "core/rack/RackSlot.h"
#include "core/util/RealtimeSwap.h"

#include <chrono>
#include <memory>

namespace c1202
{
inline constexpr int kNumDecks = 2;

struct DeckParams
{
    double speed = 1.0; // 1 = vitesse d'origine
    float trim = 1.0f, low = 1.0f, mid = 1.0f, high = 1.0f, volume = 1.0f; // gains linéaires
    float filter = 0.0f; // -1 passe-bas fermé .. 0 neutre .. +1 passe-haut
    bool cue = false;    // écoute au casque, avant le fader et le crossfader
    int destination = 7; // voie 9/10
};

struct DjParams
{
    std::array<DeckParams, kNumDecks> decks;
    float crossfader = 0.0f; // -1 = platine A .. +1 = platine B
    bool sharpCrossfader = false; // coupe franche, pour le scratch
};

struct DeckStatus
{
    std::uint32_t generation = 0; // chargement auquel se rapporte le reste
    std::uint32_t commandsDone = 0;
    double position = 0.0, speed = 0.0; // secondes, et vitesse instantanée
    bool playing = false, looping = false;
    std::int64_t stampNs = 0;

    // Position à cet instant : l'audio avance par blocs, l'affichage non.
    double positionNow() const noexcept
    {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        const double elapsed = (double) (std::chrono::duration_cast<std::chrono::nanoseconds> (now).count() - stampNs) * 1e-9;
        return std::max (0.0, position + speed * std::clamp (elapsed, 0.0, 0.1));
    }
};

class DjEngine final : public IConsoleGuest
{
public:
    DjEngine();

    // --- Thread de messages ---
    // Remplace le morceau de la platine, à l'arrêt sur `startSeconds`. Renvoie sa génération.
    std::uint32_t load (int deck, std::shared_ptr<const AudioData>, double startSeconds = 0.0);
    enum class Command { play, stop, seek, loop, endLoop, touch, drag, release };
    // seek, drag : position en secondes. loop : début et fin. touch : la main se pose sur le disque.
    void send (int deck, Command, double a = 0.0, double b = 0.0);
    std::uint32_t commandsSent (int deck) const { return decks[(size_t) deck].sent; }
    void setParams (const DjParams& p) { params.write (p); }
    DeckStatus status (int deck) { return decks[(size_t) deck].status.read(); }
    float readPeak (int deck) noexcept { return decks[(size_t) deck].meter.read(); } // avant fader
    MultiFx& effect (int deck) { return *decks[(size_t) deck].fx; }
    RackSlot& effectSlot (int deck) { return *decks[(size_t) deck].slot; }

    void record (std::shared_ptr<DiskRecorder>); // la sortie principale de la console ; nul pour arrêter
    void service(); // à appeler périodiquement

    // --- IConsoleGuest ---
    void prepare (double sampleRate, int maxBlockSize) override;
    bool render (const GuestMix&) noexcept override;
    void captureBuses (const BusBlock&, int mainBus) noexcept override;

private:
    struct Source { std::shared_ptr<const AudioData> audio; double start = 0.0; std::uint32_t generation = 0; };
    struct Order { Command type {}; double a = 0.0, b = 0.0; std::uint32_t generation = 0; };
    struct Tape { std::shared_ptr<DiskRecorder> recorder; };

    struct Deck
    {
        // Thread de messages
        std::uint32_t generation = 0, sent = 0;
        std::shared_ptr<MultiFx> fx = std::make_shared<MultiFx>();
        std::shared_ptr<RackSlot> slot = std::make_shared<RackSlot> (fx);

        RealtimeSwap<Source> source;
        SpscQueue<Order> orders { 1024 };
        TripleBuffer<DeckStatus> status;
        dsp::PeakMeter meter;

        // Thread audio. Positions en échantillons du fichier.
        std::uint32_t current = 0, done = 0;
        double position = 0.0, speed = 0.0, loopStart = 0.0, loopEnd = 0.0, hand = 0.0;
        // Fondu en cours après un saut ou un arrêt : l'ancien endroit continue le temps de s'éteindre.
        double tail = 0.0, tailSpeed = 0.0;
        float tailGain = 0.0f;
        int tailLeft = 0;
        bool playing = false, looping = false, touched = false, recovering = false;
        dsp::Smoothed audible, trim, low, mid, high, filter, output;
        std::array<dsp::Isolator, 2> isolator;
        std::array<dsp::SweepFilter, 2> lowPass, highPass;
        std::array<std::vector<float>, 2> buffer;
    };

    const Source* adopt (Deck&) noexcept; // dernier morceau publié, ou nul
    void obey (Deck&, const Source&, const Order&) noexcept;
    void jump (Deck&, double position) noexcept;
    void halt (Deck&) noexcept;
    void play (Deck&, const AudioData&, double speed, int numSamples) noexcept;
    void shape (Deck&, const DeckParams&, int numSamples) noexcept;

    std::array<Deck, kNumDecks> decks;
    TripleBuffer<DjParams> params;
    RealtimeSwap<Tape> tape;
    const dsp::SincReader& reader = dsp::SincReader::shared();
    double rate = 48000.0;
};
} // namespace c1202
