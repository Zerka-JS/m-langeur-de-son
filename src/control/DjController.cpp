#include "DjController.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace c1202
{
namespace
{
using Json    = nlohmann::ordered_json;
using Command = DjEngine::Command;

constexpr float kTargetLoudnessDb = -14.0f; // gain automatique : tous les morceaux arrivent au même niveau

double wrapHalf (double beats) { return beats - std::round (beats); } // -0,5..0,5

float eqGain (float db) { return dbToGain (db, DjController::kEqKillDb); }
} // namespace

DjController::DjController (DjEngine& e, MediaPool& p) : engine (e), pool (p)
{
    apply();
}

double DjController::position (int d) const
{
    if (target[(size_t) d])
        return *target[(size_t) d];
    return std::min (statuses[(size_t) d].positionNow(), decks[(size_t) d].length());
}

double DjController::bpm (int d) const { return decks[(size_t) d].info.bpm * decks[(size_t) d].tempo; }

void DjController::order (int d, Command type, double a, double b) 
{
    if (type == Command::seek)
        target[(size_t) d] = a;
    else if (type == Command::touch || type == Command::drag)
        target[(size_t) d].reset();
    engine.send (d, type, a, b);
}

void DjController::apply()
{
    DjParams p;
    for (size_t i = 0; i < decks.size(); ++i)
    {
        const auto& d = decks[i];
        auto& out = p.decks[i];
        out.speed       = d.tempo * (1.0 + d.nudge);
        out.trim        = dbToGain (d.trimDb);
        out.low         = eqGain (d.lowDb);
        out.mid         = eqGain (d.midDb);
        out.high        = eqGain (d.highDb);
        out.filter      = std::clamp (d.filter, -1.0f, 1.0f);
        out.volume      = dbToGain (d.volumeDb, -60.0f);
        out.cue         = d.cue;
        out.destination = d.destination;
        engine.effect ((int) i).setProgram (d.effect);
        engine.effect ((int) i).setParameter (d.effectParameter);
        engine.effectSlot ((int) i).setWet (d.effectWet);
        engine.effectSlot ((int) i).setBypass (! d.effectOn);
    }
    p.crossfader      = crossfaderPosition;
    p.sharpCrossfader = sharpCurve;
    engine.setParams (p);
}

// --- Chargement -----------------------------------------------------------------------------
bool DjController::load (int d, const std::string& path)
{
    auto& deck = at (d);
    if (deck.playing)
        return false;
    deck.error.clear();
    deck.next = pool.request (path, true);
    return true;
}

void DjController::finishLoading (int d)
{
    auto& deck = at (d);
    if (deck.next == nullptr || deck.next->state.load (std::memory_order_acquire) == Media::State::loading)
        return;
    const auto loaded = std::exchange (deck.next, nullptr);
    if (loaded->hasFailed())
    {
        deck.error = loaded->error.empty() ? "Fichier illisible." : loaded->error;
        return;
    }
    if (deck.playing) // relancée pendant le chargement : on ne coupe jamais un morceau qui joue
    {
        deck.error = "Platine en lecture : chargement annulé.";
        return;
    }
    remember (d);
    deck.media = loaded;
    deck.path  = loaded->path;
    deck.info  = {};
    deck.info.bpm       = loaded->analysis.bpm;
    deck.info.firstBeat = loaded->analysis.firstBeat;
    if (const auto it = library.find (deck.path); it != library.end())
        deck.info = it->second;
    // Jamais au point d'écrêter : un vieux morceau très dynamique garde ses crêtes.
    const float headroom = -gainToDb (std::max (loaded->analysis.peak, 0.01f));
    deck.trimDb  = std::round (std::clamp (std::min (kTargetLoudnessDb - loaded->analysis.loudnessDb, headroom + 1.0f), -12.0f, 12.0f) * 10.0f) / 10.0f;
    deck.looping = false;
    deck.loopIn.reset();
    deck.nudge = 0.0;
    if (! deck.sync)
        deck.tempo = 1.0;
    previewing[(size_t) d] = false;
    taps[(size_t) d].clear();
    generations[(size_t) d] = engine.load (d, loaded->audio, deck.info.cue);
    target[(size_t) d]      = deck.info.cue;
    remember (d);
    apply();
}

void DjController::eject (int d)
{
    auto& deck = at (d);
    if (deck.playing)
        return;
    remember (d);
    generations[(size_t) d] = engine.load (d, nullptr);
    target[(size_t) d].reset();
    deck.media.reset();
    deck.next.reset();
    deck.path.clear();
    deck.error.clear();
    deck.info    = {};
    deck.looping = false;
}

// --- Transport ------------------------------------------------------------------------------
void DjController::togglePlay (int d)
{
    auto& deck = at (d);
    if (! deck.isLoaded())
        return;
    previewing[(size_t) d] = false; // PLAY pendant l'écoute du repère : la lecture continue
    if (deck.playing)
    {
        deck.playing = false;
        return order (d, Command::stop);
    }
    // Synchronisée, elle part en phase avec l'autre platine, sans qu'il faille viser le temps.
    const int other = 1 - d;
    if (deck.sync && deck.info.bpm > 0.0 && decks[(size_t) other].playing && decks[(size_t) other].info.bpm > 0.0)
    {
        double start = position (d) + phaseError (d, other) * beatLength (deck);
        if (start < 0.0)
            start += beatLength (deck);
        order (d, Command::seek, start);
    }
    deck.playing = true;
    order (d, Command::play);
}

void DjController::stopAll()
{
    for (int d = 0; d < kNumDecks; ++d)
    {
        at (d).playing = previewing[(size_t) d] = false;
        order (d, Command::stop);
    }
}

void DjController::cueDown (int d)
{
    auto& deck = at (d);
    if (! deck.isLoaded())
        return;
    if (deck.playing)
    {
        deck.playing = false;
        order (d, Command::stop);
        return order (d, Command::seek, deck.info.cue);
    }
    if (std::abs (position (d) - deck.info.cue) < 0.02) // déjà dessus : écoute tant que le bouton est tenu
    {
        previewing[(size_t) d] = deck.playing = true;
        return order (d, Command::play);
    }
    deck.info.cue = position (d);
    remember (d);
}

void DjController::cueUp (int d)
{
    if (! std::exchange (previewing[(size_t) d], false))
        return;
    at (d).playing = false;
    order (d, Command::stop);
    order (d, Command::seek, at (d).info.cue);
}

void DjController::seek (int d, double seconds)
{
    if (at (d).isLoaded())
        order (d, Command::seek, std::clamp (seconds, 0.0, at (d).length()));
}

void DjController::beatJump (int d, double beats)
{
    auto& deck = at (d);
    const double shift = beats * beatLength (deck);
    if (deck.looping) // la boucle se déplace avec la lecture
    {
        const double start = std::clamp (deck.loop[0] + shift, 0.0, std::max (0.0, deck.length() - (deck.loop[1] - deck.loop[0])));
        deck.loop = { start, start + deck.loop[1] - deck.loop[0] };
        seek (d, position (d) + shift);
        return order (d, Command::loop, deck.loop[0], deck.loop[1]);
    }
    seek (d, position (d) + shift);
}

void DjController::touch (int d) { if (at (d).isLoaded()) order (d, Command::touch); }
void DjController::drag (int d, double seconds) { order (d, Command::drag, seconds); }
void DjController::release (int d) { order (d, Command::release); }

// --- Repères et boucles ---------------------------------------------------------------------
double DjController::snapToBeat (const DjDeck& k, double seconds) const
{
    if (k.info.bpm <= 0.0)
        return seconds;
    const double beat = beatLength (k);
    return std::max (0.0, k.info.firstBeat + std::round ((seconds - k.info.firstBeat) / beat) * beat);
}

void DjController::hotCue (int d, int index)
{
    auto& deck = at (d);
    if (! deck.isLoaded())
        return;
    auto& cue = deck.info.hotCues[(size_t) index];
    if (cue)
        return seek (d, *cue);
    cue = deck.playing ? snapToBeat (deck, position (d)) : position (d); // en lecture, calé sur le temps
    remember (d);
}

void DjController::clearHotCue (int d, int index)
{
    at (d).info.hotCues[(size_t) index].reset();
    remember (d);
}

void DjController::toggleBeatLoop (int d, double beats)
{
    auto& deck = at (d);
    if (! deck.isLoaded())
        return;
    if (deck.looping && std::abs (deck.loop[1] - deck.loop[0] - beats * beatLength (deck)) < 0.001)
        return endLoop (d);
    deck.loopBeats = beats;
    double start = deck.looping ? deck.loop[0] : snapToBeat (deck, position (d));
    if (! deck.looping && start > position (d)) // la boucle part du temps en cours, pas du suivant
        start = std::max (0.0, start - beatLength (deck));
    deck.loop    = { start, std::min (deck.length(), start + beats * beatLength (deck)) };
    deck.looping = true;
    order (d, Command::loop, deck.loop[0], deck.loop[1]);
}

void DjController::loopIn (int d)
{
    auto& deck = at (d);
    if (! deck.isLoaded())
        return;
    deck.loopIn = snapToBeat (deck, position (d));
    if (deck.looping)
        endLoop (d);
}

void DjController::loopOut (int d)
{
    auto& deck = at (d);
    if (! deck.isLoaded() || ! deck.loopIn)
        return;
    double end = snapToBeat (deck, position (d));
    if (end <= *deck.loopIn)
        end = *deck.loopIn + beatLength (deck);
    deck.loop      = { *deck.loopIn, std::min (deck.length(), end) };
    deck.looping   = true;
    deck.loopBeats = std::max (0.125, (deck.loop[1] - deck.loop[0]) / beatLength (deck));
    order (d, Command::loop, deck.loop[0], deck.loop[1]);
}

void DjController::resizeLoop (int d, double factor)
{
    auto& deck = at (d);
    deck.loopBeats = std::clamp (deck.loopBeats * factor, 1.0 / 8.0, 32.0);
    if (! deck.looping)
        return;
    deck.loop[1] = std::min (deck.length(), deck.loop[0] + deck.loopBeats * beatLength (deck));
    order (d, Command::loop, deck.loop[0], deck.loop[1]);
}

void DjController::endLoop (int d)
{
    at (d).looping = false;
    order (d, Command::endLoop);
}

// --- Tempo ----------------------------------------------------------------------------------
void DjController::setTempo (int d, double tempo)
{
    auto& deck = at (d);
    deck.sync  = false;
    deck.nudge = 0.0;
    deck.tempo = std::clamp (tempo, 1.0 - deck.tempoRange, 1.0 + deck.tempoRange);
    apply();
}

void DjController::setTempoRange (int d, double range)
{
    auto& deck = at (d);
    deck.tempoRange = std::clamp (range, 0.04, 0.5);
    if (! deck.sync)
        setTempo (d, deck.tempo);
}

double DjController::octave (double from, double to)
{
    double best = 1.0;
    for (const double factor : { 0.5, 2.0 })
        if (std::abs (std::log2 (to * factor / from)) < std::abs (std::log2 (to * best / from)))
            best = factor;
    return best;
}

double DjController::phaseError (int d, int master) const
{
    const auto& mine = decks[(size_t) d];
    const auto& other = decks[(size_t) master];
    const double factor = octave (mine.info.bpm, bpm (master));
    const double theirBeat = (position (master) - other.info.firstBeat) * other.info.bpm / 60.0 * factor;
    const double myBeat    = (position (d) - mine.info.firstBeat) * mine.info.bpm / 60.0;
    return wrapHalf (theirBeat - myBeat);
}

void DjController::toggleSync (int d)
{
    auto& deck = at (d);
    const int other = 1 - d;
    if (deck.sync)
    {
        deck.sync  = false;
        deck.nudge = 0.0;
        return apply();
    }
    if (deck.info.bpm <= 0.0 || decks[(size_t) other].info.bpm <= 0.0)
        return; // pas de tempo : rien à caler
    decks[(size_t) other].sync = false; // l'autre platine donne le tempo
    decks[(size_t) other].nudge = 0.0;
    deck.sync = true;
    deck.tempo = bpm (other) * octave (deck.info.bpm, bpm (other)) / deck.info.bpm;
    if (deck.playing && decks[(size_t) other].playing)
        seek (d, position (d) + phaseError (d, other) * beatLength (deck));
    apply();
}

void DjController::setBpm (int d, double bpm)
{
    auto& deck = at (d);
    if (! deck.isLoaded() || ! std::isfinite (bpm) || bpm < 30.0 || bpm > 300.0)
        return;
    // Le temps le plus proche de la lecture ne bouge pas : la grille se resserre ou s'écarte autour.
    const double anchor = snapToBeat (deck, position (d));
    deck.info.bpm       = bpm;
    deck.info.firstBeat = std::fmod (anchor, beatLength (deck));
    remember (d);
}

void DjController::tapTempo (int d, double now)
{
    auto& t = taps[(size_t) d];
    if (! t.empty() && now - t.back() > 2.0)
        t.clear();
    t.push_back (now);
    if (t.size() > 12)
        t.erase (t.begin());
    if (t.size() < 4)
        return;
    setBpm (d, 60.0 * (double) (t.size() - 1) / (t.back() - t.front()) / at (d).tempo);
}

void DjController::setFirstBeatHere (int d)
{
    auto& deck = at (d);
    if (! deck.isLoaded())
        return;
    deck.info.firstBeat = std::fmod (position (d), beatLength (deck));
    remember (d);
}

// --- Suivi ----------------------------------------------------------------------------------
void DjController::pump()
{
    engine.service();
    for (int d = 0; d < kNumDecks; ++d)
    {
        finishLoading (d);
        auto& deck  = at (d);
        const auto status = engine.status (d);
        // Tant que l'audio n'a pas exécuté le dernier ordre, l'intention de l'utilisateur prime.
        if (status.commandsDone == engine.commandsSent (d) && status.generation == generations[(size_t) d])
        {
            target[(size_t) d].reset();
            deck.playing = status.playing; // fin du morceau
            if (! deck.playing)
                previewing[(size_t) d] = false;
        }
        statuses[(size_t) d] = status;
    }

    for (int d = 0; d < kNumDecks; ++d)
    {
        auto& deck = at (d);
        const int other = 1 - d;
        const auto& master = decks[(size_t) other];
        if (! deck.sync || deck.info.bpm <= 0.0 || master.info.bpm <= 0.0)
            continue;
        const double wanted = bpm (other) * octave (deck.info.bpm, bpm (other)) / deck.info.bpm;
        // Verrouillage en phase : une dérive se rattrape par une poussée trop faible pour s'entendre.
        const bool together = deck.playing && master.playing && ! deck.looping && ! master.looping;
        const double push   = together ? std::clamp (0.3 * phaseError (d, other), -0.02, 0.02) : 0.0;
        if (wanted != deck.tempo || push != deck.nudge)
        {
            deck.tempo = wanted;
            deck.nudge = push;
            apply();
        }
    }
}

bool DjController::startRecording (const std::string& path, double sampleRate)
{
    if (recorder != nullptr || sampleRate <= 0.0)
        return false;
    auto fresh = std::make_shared<DiskRecorder> (path, sampleRate, 2);
    if (fresh->hasFailed())
        return false;
    recorder = std::move (fresh);
    engine.record (recorder);
    return true;
}

std::string DjController::stopRecording()
{
    if (recorder == nullptr)
        return {};
    engine.record (nullptr);
    const auto path = recorder->path();
    recorder->finish();
    recorder.reset();
    return path;
}

// --- Mémoire --------------------------------------------------------------------------------
void DjController::remember (int d)
{
    const auto& deck = at (d);
    if (! deck.path.empty())
        library[deck.path] = deck.info;
}

std::optional<DjTrackInfo> DjController::known (const std::string& path) const
{
    const auto it = library.find (path);
    return it == library.end() ? std::nullopt : std::optional (it->second);
}

std::string DjController::toJson() const
{
    Json root;
    root["folder"]          = folder;
    root["sharpCrossfader"] = sharpCurve;
    auto platters = Json::array();
    for (const auto& d : decks)
        platters.push_back ({ { "destination", d.destination }, { "tempoRange", d.tempoRange }, { "effect", d.effect },
                              { "effectWet", d.effectWet }, { "effectParameter", d.effectParameter }, { "path", d.path } });
    root["decks"] = std::move (platters);
    auto tracks = Json::object();
    for (const auto& [path, info] : library)
    {
        auto cues = Json::array();
        for (const auto& c : info.hotCues)
            cues.push_back (c ? Json (*c) : Json (nullptr));
        tracks[path] = { { "bpm", info.bpm }, { "firstBeat", info.firstBeat }, { "cue", info.cue }, { "hotCues", std::move (cues) } };
    }
    root["tracks"] = std::move (tracks);
    return root.dump (1, ' ', false, Json::error_handler_t::replace);
}

void DjController::restore (std::string_view text)
{
    const auto root = Json::parse (text, nullptr, false);
    if (! root.is_object())
        return;
    const auto number = [] (const Json& j, const char* key, double fallback, double low, double high)
    {
        const auto it = j.find (key);
        return it != j.end() && it->is_number() ? std::clamp (it->get<double>(), low, high) : fallback;
    };
    if (const auto it = root.find ("folder"); it != root.end() && it->is_string())
        folder = it->get<std::string>();
    if (const auto it = root.find ("sharpCrossfader"); it != root.end() && it->is_boolean())
        sharpCurve = it->get<bool>();
    if (const auto it = root.find ("tracks"); it != root.end() && it->is_object())
        for (const auto& [path, j] : it->items())
        {
            if (! j.is_object())
                continue;
            DjTrackInfo info;
            info.bpm       = number (j, "bpm", 0.0, 0.0, 300.0);
            info.firstBeat = number (j, "firstBeat", 0.0, 0.0, 10.0);
            info.cue       = number (j, "cue", 0.0, 0.0, 1.0e6);
            if (const auto cues = j.find ("hotCues"); cues != j.end() && cues->is_array())
                for (size_t i = 0; i < std::min (cues->size(), info.hotCues.size()); ++i)
                    if ((*cues)[i].is_number())
                        info.hotCues[i] = std::max (0.0, (*cues)[i].get<double>());
            library[path] = info;
        }
    if (const auto it = root.find ("decks"); it != root.end() && it->is_array())
        for (size_t i = 0; i < std::min (it->size(), decks.size()); ++i)
            if (const auto& j = (*it)[i]; j.is_object())
            {
                auto& d = decks[i];
                d.destination     = (int) number (j, "destination", d.destination, 0, kNumDestinations - 1);
                d.tempoRange      = number (j, "tempoRange", d.tempoRange, 0.04, 0.5);
                d.effect          = (int) number (j, "effect", d.effect, 0, spec::kNumPrograms - 1);
                d.effectWet       = (float) number (j, "effectWet", d.effectWet, 0, 1);
                d.effectParameter = (float) number (j, "effectParameter", d.effectParameter, 0, 1);
                if (const auto path = j.find ("path"); path != j.end() && path->is_string() && ! path->get<std::string>().empty())
                    load ((int) i, path->get<std::string>()); // les platines reviennent garnies, à l'arrêt
            }
    apply();
}
} // namespace c1202
