// Projet du studio : pistes, clips et automation. Types valeur, sans dépendance : annuler revient à
// remettre une copie. Tous les temps sont en secondes, donc indépendants de la carte son.
#pragma once

#include "core/model/ConsoleState.h"
#include "core/dsp/ConsoleGuest.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace c1202
{
inline constexpr int kMaxStudioTracks = 64;

// Ce qu'une piste enregistre.
struct RecordSource
{
    enum class Kind { none, input, channel, bus }; // input : entrée brute ; channel : voie avec ses effets
    Kind kind = Kind::none;
    int index = 0;

    bool operator== (const RecordSource&) const = default;
};

struct StudioClip
{
    std::uint64_t id = 0;
    std::string path;       // fichier audio, jamais modifié
    std::string name;
    double start = 0.0;     // place sur la ligne de temps
    double offset = 0.0;    // début utilisé dans le fichier
    double length = 0.0;
    float gainDb = 0.0f;
    double fadeIn = 0.0, fadeOut = 0.0;
    bool mute = false;

    double end() const noexcept { return start + length; }
    bool operator== (const StudioClip&) const = default;
};

struct AutomationPoint
{
    double time = 0.0;
    float db = 0.0f; // s'ajoute au fader
    bool operator== (const AutomationPoint&) const = default;
};

struct StudioTrack
{
    std::uint64_t id = 0;
    int slot = 0;           // place dans le moteur audio, fixe pendant toute la vie de la piste
    int colour = 0;
    std::string name;
    float volumeDb = 0.0f;  // −60 dB = coupé, comme un fader de la console
    float pan = 0.0f;
    float highDb = 0.0f, midDb = 0.0f, lowDb = 0.0f;
    bool mute = false, solo = false, armed = false;
    RecordSource input;
    int output = kUsbDestination; // voie de la console où la piste arrive
    std::vector<StudioClip> clips;
    bool automationShown = false, automationOn = true;
    std::vector<AutomationPoint> volumeCurve; // triée

    bool operator== (const StudioTrack&) const = default;
};

struct StudioProject
{
    std::string name = "Sans titre";
    double bpm = 120.0;
    int beatsPerBar = 4;
    bool metronome = false, countIn = false;
    bool looping = false;
    double loopStart = 0.0, loopEnd = 8.0;
    std::vector<StudioTrack> tracks;
    std::uint64_t nextId = 1;

    bool operator== (const StudioProject&) const = default;

    // --- Lecture ---
    double beat() const noexcept { return 60.0 / bpm; }
    double bar() const noexcept { return beat() * beatsPerBar; }
    double end() const noexcept; // fin du dernier clip
    const StudioTrack* track (std::uint64_t id) const;
    StudioTrack* track (std::uint64_t id);
    const StudioClip* clip (std::uint64_t id) const;
    StudioClip* clip (std::uint64_t id);
    StudioTrack* trackOf (std::uint64_t clipId);

    // --- Édition. Un identifiant périmé est sans effet. ---
    StudioTrack* addTrack (std::string trackName); // nul quand les 64 places sont prises
    void removeTrack (std::uint64_t id);
    void moveTrack (std::uint64_t id, int position);
    StudioClip* addClip (std::uint64_t trackId, StudioClip);
    void removeClip (std::uint64_t id);
    void moveClip (std::uint64_t id, double start, std::uint64_t toTrack);
    std::uint64_t splitClip (std::uint64_t id, double time); // identifiant de la partie droite, 0 si rien à couper
    void trimStart (std::uint64_t id, double start);
    void trimEnd (std::uint64_t id, double end, double fileLength);
    void eraseRange (std::uint64_t trackId, double from, double to); // fait place à une nouvelle prise
    bool crossfade (std::uint64_t left, std::uint64_t right); // clips d'une même piste qui se chevauchent

    void sanitise();
};

// Valeur de la courbe à un instant, en dB ; 0 si elle est vide.
float automationAt (const std::vector<AutomationPoint>&, double time) noexcept;

namespace studio
{
inline constexpr const char* kFormatName = "console1202.studio";
inline constexpr int kFormatVersion = 1;

// `folder` : dossier du fichier projet. Les sons qui s'y trouvent sont notés relativement, le dossier
// entier peut donc changer de place ou de machine.
std::string toJson (const StudioProject&, const std::string& folder = {});

struct LoadResult { std::optional<StudioProject> project; std::string error; };
LoadResult fromJson (std::string_view, const std::string& folder = {});
} // namespace studio
} // namespace c1202
