// Pilote les platines, sur le thread de messages : chargement, points de repère, boucles calées sur les
// temps, synchronisation des tempos. L'interface ne parle qu'à lui.
#pragma once

#include "MediaPool.h"
#include "core/dj/DjEngine.h"

#include <map>
#include <optional>
#include <string_view>

namespace c1202
{
inline constexpr int kNumHotCues = 8;

// Ce qu'on retient d'un morceau d'une fois sur l'autre.
struct DjTrackInfo
{
    double bpm = 0.0, firstBeat = 0.0;
    double cue = 0.0;
    std::array<std::optional<double>, kNumHotCues> hotCues;

    bool operator== (const DjTrackInfo&) const = default;
};

struct DjDeck
{
    std::string path;                   // vide : platine vide
    std::shared_ptr<const Media> media; // celui qui joue, une fois prêt
    std::shared_ptr<const Media> next;  // en cours de chargement
    std::string error;
    DjTrackInfo info;

    double tempo = 1.0;      // position du curseur de tempo
    double tempoRange = 0.08; // ± 8 %, comme sur une platine vinyle
    double nudge = 0.0;      // poussée passagère de la main
    bool sync = false, playing = false;
    double loopBeats = 4.0;
    std::optional<double> loopIn;
    std::array<double, 2> loop {};      // début et fin, si `looping`
    bool looping = false;

    float trimDb = 0.0f, lowDb = 0.0f, midDb = 0.0f, highDb = 0.0f, filter = 0.0f;
    float volumeDb = 0.0f;
    bool cue = false;
    int destination = 7;
    int effect = 8;          // programme de MultiFx : DELAY 2
    float effectWet = 0.5f, effectParameter = 0.5f;
    bool effectOn = false;

    bool isLoaded() const noexcept { return media != nullptr; }
    double length() const noexcept { return media != nullptr ? media->audio->seconds() : 0.0; }
};

class DjController
{
public:
    // Coupure franche des potards d'égaliseur, comme sur une table de DJ.
    static constexpr float kEqKillDb = -40.0f, kEqMaxDb = 6.0f;

    DjController (DjEngine&, MediaPool&);

    const DjDeck& deck (int d) const { return decks[(size_t) d]; }
    double position (int d) const; // secondes, à cet instant
    double bpm (int d) const;      // tempo entendu, curseur compris

    // --- Chargement ---
    // Refusé sur une platine en lecture : renvoie false, le morceau en cours continue.
    bool load (int d, const std::string& path);
    void eject (int d);

    // --- Transport ---
    void togglePlay (int d);
    void stopAll();
    bool isPlaying() const { return decks[0].playing || decks[1].playing; }
    void cueDown (int d); // en lecture : retour au repère. À l'arrêt : pose le repère, ou l'écoute tant qu'on tient
    void cueUp (int d);
    void seek (int d, double seconds);
    void beatJump (int d, double beats);
    void touch (int d);
    void drag (int d, double seconds); // vers cette position
    void release (int d);
    void setNudge (int d, double amount) { decks[(size_t) d].nudge = amount; apply(); }

    // --- Repères et boucles ---
    void hotCue (int d, int index); // pose, ou rejoint
    void clearHotCue (int d, int index);
    void toggleBeatLoop (int d, double beats);
    void loopIn (int d);
    void loopOut (int d);
    void resizeLoop (int d, double factor);
    void endLoop (int d);

    // --- Tempo ---
    void setTempo (int d, double tempo); // reprend la main sur la synchronisation
    void setTempoRange (int d, double range);
    void toggleSync (int d);
    void setBpm (int d, double bpm);     // correction de la valeur détectée
    void tapTempo (int d, double nowSeconds);
    void setFirstBeatHere (int d);

    // --- Table ---
    template <typename Change> void edit (int d, Change&& change)
    {
        change (decks[(size_t) d]);
        apply();
    }
    void setCrossfader (float position) { crossfaderPosition = std::clamp (position, -1.0f, 1.0f); apply(); }
    float crossfader() const noexcept { return crossfaderPosition; }
    void setSharpCrossfader (bool sharp) { sharpCurve = sharp; apply(); }
    bool sharpCrossfader() const noexcept { return sharpCurve; }

    // --- Enregistrement du set : sortie principale de la console ---
    bool startRecording (const std::string& path, double sampleRate);
    std::string stopRecording(); // chemin du fichier
    const DiskRecorder* recording() const noexcept { return recorder.get(); }

    void pump(); // à appeler 30 à 60 fois par seconde
    float readPeak (int d) { return engine.readPeak (d); }

    // --- Mémoire des morceaux et préférences ---
    std::optional<DjTrackInfo> known (const std::string& path) const;
    std::string toJson() const;
    void restore (std::string_view json);

    std::string folder; // dernier dossier ouvert dans l'explorateur

private:
    DjDeck& at (int d) { return decks[(size_t) d]; }
    void apply();
    void remember (int d);
    void order (int d, DjEngine::Command, double a = 0.0, double b = 0.0);
    void finishLoading (int d);
    double beatLength (const DjDeck& k) const { return k.info.bpm > 0.0 ? 60.0 / k.info.bpm : 0.5; }
    double snapToBeat (const DjDeck& k, double seconds) const;
    // Facteur 0,5, 1 ou 2 qui rapproche le plus les deux tempos.
    static double octave (double from, double to);
    double phaseError (int d, int master) const; // en temps, -0,5..0,5 : ce qu'il manque à la platine

    DjEngine& engine;
    MediaPool& pool;
    std::array<DjDeck, kNumDecks> decks;
    std::array<DeckStatus, kNumDecks> statuses;
    std::array<std::uint32_t, kNumDecks> generations {};
    std::array<std::optional<double>, kNumDecks> target; // saut demandé, pas encore exécuté
    std::array<bool, kNumDecks> previewing {}; // CUE tenu à l'arrêt
    std::array<std::vector<double>, kNumDecks> taps;
    float crossfaderPosition = 0.0f;
    bool sharpCurve = false;
    std::map<std::string, DjTrackInfo> library;
    std::shared_ptr<DiskRecorder> recorder;
};
} // namespace c1202
