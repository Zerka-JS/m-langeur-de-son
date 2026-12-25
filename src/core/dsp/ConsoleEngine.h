// Traitement audio de la console, réparti sur les deux points d'insertion du moteur de routage.
//
//  processStrips : entrée, PAD, gain, coupe-bas, EQ, inserts, pan, prélèvement des départs et du PFL
//  processBuses  : bus FX, retours, AUX SEND, insert master, écoute PFL, correction des sorties
//
// Le fader, le mute, le solo et les routes sont appliqués par le moteur ENTRE les deux appels.
#pragma once

#include "ConsoleGuest.h"
#include "DspPrimitives.h"
#include "ParametricEq.h"
#include "core/rack/Rack.h"
#include "core/util/RealtimeSwap.h"
#include "routing/IRouterAudioProcessor.h"

#include <array>
#include <atomic>
#include <vector>

namespace c1202
{
class ConsoleEngine final : public IRouterAudioProcessor
{
public:
    enum class InsertPoint { preFader, postFader };

    ConsoleEngine();

    // Avant le démarrage du moteur de routage. L'invité doit survivre à l'audio.
    void addGuest (IConsoleGuest& guest) { guests.push_back (&guest); }

    // --- Thread de messages ------------------------------------------------------------------
    void setState (const ConsoleState&);          // copie les réglages vers le thread audio
    // Correction du casque ou des enceintes branchés sur A1..A5. Dernier maillon : un enregistrement n'en garde rien.
    using OutputEqs = std::array<EqSettings, kNumHardwareBuses>;
    void setOutputEqs (const OutputEqs& eqs) { outputEqs.write (eqs); }
    Rack& channelRack (int channel, InsertPoint); // propriété du moteur, valable à vie
    Rack& fxRack (int bus) { return fxRacks[(size_t) bus]; }
    Rack& usbReturnRack() { return usbRack; }
    Rack& masterRack() { return master; }

    // À appeler périodiquement. (Re)prépare la chaîne si le moteur a changé de fréquence ou de taille
    // de bloc. Tant que ce n'est pas fait l'audio traverse la console sans traitement.
    void service();

    double sampleRate() const noexcept { return preparedRate; }
    int blockSize() const noexcept { return lastBlock.load (std::memory_order_relaxed); }

    // preFader : part de `strips` due aux inserts placés avant le fader.
    struct Latency { int strips = 0, fx = 0, masterInsert = 0, preFader = 0; int total() const { return strips + fx + masterInsert; } };
    Latency latency() const noexcept;

    float readChannelPeak (int channel) noexcept { return channelMeters[(size_t) channel].read(); }
    float readFxPeak (int bus) noexcept { return fxMeters[(size_t) bus].read(); }
    // Part de la durée d'un bloc consommée par la console (moyenne glissante).
    float cpuLoad() const noexcept { return load.load (std::memory_order_relaxed); }

    // --- Thread audio ------------------------------------------------------------------------
    void processStrips (const StripBlock&) noexcept override;
    void processBuses (const BusBlock&) noexcept override;

private:
    struct ChannelParams
    {
        int strip;
        MonoSource source;
        bool stereo, usb, lowCut, auxPre, pfl;
        float inputGain, high, mid, low, aux, panLeft, panRight;
        std::array<float, kNumFxBuses> fx;
    };
    struct Params // copiable octet par octet : passe par le TripleBuffer
    {
        std::array<ChannelParams, spec::kNumChannels> channels;
        std::array<float, kNumFxBuses> fxSend, fxToMix, fxToAux;
        float auxMaster;
        int usbStrip, mainBus, monitorBus, auxBus;
        std::array<RouteMask, kNumFxBuses> fxRoutes;
        bool anyPfl, compensate;
    };
    struct Channel // état audio d'une voie
    {
        std::array<dsp::Biquad, 2> lowCut, high, mid, low;
        std::array<float, 3> appliedEq {}; // gains (dB) actuellement chargés dans les filtres
        dsp::Smoothed input, auxPre, auxPost, panL, panR, fader, audible, usbMix, lowCutMix, pfl;
        std::array<dsp::Smoothed, kNumFxBuses> fx;
        std::array<dsp::DelayLine, 2> alignPre, alignPost;
    };
    using StereoBuffer = std::array<std::vector<float>, 2>;

    // Porte séparant traitement et préparation, sans verrou côté audio.
    bool enter (double rate, int numSamples) noexcept;
    void leave() noexcept { insideAudio.store (false, std::memory_order_seq_cst); }
    void prepare (double rate, int maxBlock);
    void processChannel (size_t index, const ChannelParams&, const StripBlock&, bool usbAvailable, int maxPre, int maxPost) noexcept;
    void updateEq (Channel&, const ChannelParams&, int numSamples, bool force) noexcept;
    void welcomeGuests (const StripBlock&) noexcept;

    TripleBuffer<Params> params;
    TripleBuffer<OutputEqs> outputEqs;
    std::array<ParametricEq, kNumHardwareBuses> correction;
    Params active {}; // thread audio

    std::array<Rack, spec::kNumChannels> preRacks, postRacks;
    std::array<Rack, kNumFxBuses> fxRacks;
    Rack usbRack, master;

    std::array<Channel, spec::kNumChannels> channels;
    std::array<std::array<dsp::DelayLine, 2>, kNumStrips> stripAlign; // strips hors console et retour USB
    dsp::Smoothed usbReturnGain; // retour USB coupé quand une voie stéréo le prend en entrée
    std::array<StereoBuffer, kNumFxBuses> fxMix;
    std::array<std::array<dsp::DelayLine, 2>, kNumFxBuses> fxAlign;
    std::array<std::array<dsp::DelayLine, 2>, kNumBuses> busAlign;
    std::array<dsp::Smoothed, kNumFxBuses> fxSendGain, fxMixGain, fxAuxGain;
    dsp::Smoothed auxGain, pflFade;
    StereoBuffer pflMix, usbRaw;
    std::vector<float> auxPreMix, auxPostMix, faderRamp;
    dsp::DelayLine auxPreAlign;

    std::array<dsp::PeakMeter, spec::kNumChannels> channelMeters;
    std::array<dsp::PeakMeter, kNumFxBuses> fxMeters;

    // Demande de (re)préparation émise par le thread audio.
    std::atomic<double> wantedRate { 0.0 };
    std::atomic<int> wantedBlock { 0 };
    std::atomic<bool> ready { false }, insideAudio { false };
    double preparedRate = 0.0;
    int preparedBlock = 0;
    bool stripsDone = false; // processStrips() a bien précédé processBuses() dans ce bloc
    std::vector<IConsoleGuest*> guests;
    std::vector<float> guestScratch;
    bool cueWanted = false; // PFL d'une voie, ou écoute demandée par un invité
    double blockSeconds = 0.0;
    std::atomic<float> load { 0.0f };
    std::atomic<int> lastBlock { 0 };
};
} // namespace c1202
