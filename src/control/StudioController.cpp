#include "StudioController.h"

#include <algorithm>
#include <ctime>
#include <set>

namespace c1202
{
namespace
{
constexpr size_t kMaxUndo = 200;
constexpr double kMergeSeconds = 1.0;

double now() { return std::chrono::duration<double> (std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string timeStamp()
{
    const auto t = std::time (nullptr);
    std::tm local {};
   #ifdef _WIN32
    localtime_s (&local, &t);
   #else
    localtime_r (&t, &local);
   #endif
    char text[32] {};
    std::strftime (text, sizeof text, "%Y-%m-%d %H-%M-%S", &local);
    return text;
}

// Nom de fichier valable sous Windows comme sous Linux.
std::string safeName (std::string name)
{
    for (auto& c : name)
        if (std::string_view ("<>:\"/\\|?*").find (c) != std::string_view::npos || (unsigned char) c < 32)
            c = '-';
    while (! name.empty() && (name.back() == '.' || name.back() == ' '))
        name.pop_back();
    return name.empty() ? "Piste" : name;
}

bool isMono (RecordSource s) { return s.kind != RecordSource::Kind::bus && ! spec::isStereoChannel (s.index); }
} // namespace

StudioController::StudioController (StudioEngine& e, const ConsoleEngine& c, MediaPool& p, std::string recordingFolder)
    : engine (e), console (c), pool (p), folder (std::move (recordingFolder))
{
    changed();
}

// --- Projet ---------------------------------------------------------------------------------
void StudioController::remember (const std::string& what, const std::string& merge)
{
    redoStack.clear();
    const bool recent = ! undoStack.empty() && (merge.starts_with ("geste") || now() - undoStack.back().time < kMergeSeconds);
    if (! merge.empty() && recent && undoStack.back().merge == merge)
    {
        undoStack.back().time = now();
        return;
    }
    undoStack.push_back ({ what, merge, current, now() });
    if (undoStack.size() > kMaxUndo)
        undoStack.pop_front();
}

void StudioController::changed()
{
    current.sanitise();
    for (const auto& t : current.tracks)
        for (const auto& c : t.clips)
            if (auto& sound = sounds[c.path]; sound == nullptr)
            {
                sound = pool.request (c.path);
                awaited.push_back (c.path);
            }
    ++changes;
    engine.publish (buildPlan());
}

std::unique_ptr<StudioPlan> StudioController::buildPlan() const
{
    auto plan = std::make_unique<StudioPlan>();
    plan->beat        = current.beat();
    plan->beatsPerBar = current.beatsPerBar;
    plan->metronome   = current.metronome;
    plan->looping     = current.looping;
    plan->loopStart   = current.loopStart;
    plan->loopEnd     = current.loopEnd;
    const bool anySolo = std::any_of (current.tracks.begin(), current.tracks.end(), [] (const auto& t) { return t.solo; });
    for (const auto& t : current.tracks)
    {
        StudioPlan::Track out;
        out.slot    = t.slot;
        out.output  = t.output;
        out.gain    = dbToGain (t.volumeDb, kFaderMinDb);
        out.left    = std::min (1.0f, 1.0f - t.pan);
        out.right   = std::min (1.0f, 1.0f + t.pan);
        out.highDb  = t.highDb;
        out.midDb   = t.midDb;
        out.lowDb   = t.lowDb;
        out.audible = ! t.mute && (! anySolo || t.solo);
        if (t.automationOn)
            out.curve = t.volumeCurve;
        for (const auto& c : t.clips)
        {
            const auto it = sounds.find (c.path);
            if (c.mute || it == sounds.end() || it->second == nullptr || ! it->second->isReady())
                continue;
            out.clips.push_back ({ it->second->audio, c.start, c.offset, c.length, c.fadeIn, c.fadeOut, dbToGain (c.gainDb, kFaderMinDb) });
        }
        plan->tracks.push_back (std::move (out));
    }
    return plan;
}

void StudioController::restore (std::deque<Step>& from, std::deque<Step>& to)
{
    if (from.empty() || isRecording())
        return;
    auto step = std::move (from.back());
    from.pop_back();
    to.push_back ({ step.what, {}, current, 0.0 });
    // La boucle, le métronome et le tempo d'affichage restent où l'utilisateur vient de les mettre.
    step.before.looping   = current.looping;
    step.before.loopStart = current.loopStart;
    step.before.loopEnd   = current.loopEnd;
    step.before.metronome = current.metronome;
    step.before.countIn   = current.countIn;
    current = std::move (step.before);
    changed();
}

void StudioController::undo() { restore (undoStack, redoStack); }
void StudioController::redo() { restore (redoStack, undoStack); }

void StudioController::open (StudioProject p)
{
    if (isRecording())
        return;
    stop();
    undoStack.clear();
    redoStack.clear();
    imports.clear();
    awaited.clear();
    const auto previous = std::move (sounds); // gardés le temps que le nouveau projet reprenne les siens
    sounds.clear();
    current = std::move (p);
    changed();
    seek (0.0);
}

// --- Transport ------------------------------------------------------------------------------
void StudioController::play()
{
    if (playing)
        return;
    playing = true;
    engine.play();
}

void StudioController::stop()
{
    if (session != nullptr && ! finishing)
    {
        engine.record (nullptr);
        finishing = true;
        finishBy  = now() + 0.5; // si l'audio est à l'arrêt, on n'attend pas sa réponse
    }
    playing = false;
    engine.stop();
}

void StudioController::seek (double seconds)
{
    if (isRecording())
        return;
    pendingPosition = std::max (0.0, seconds);
    engine.seek (*pendingPosition);
}

// --- Enregistrement -------------------------------------------------------------------------
bool StudioController::startRecording (std::string& error)
{
    if (isRecording())
        return true;
    const double rate = console.sampleRate();
    if (rate <= 0.0)
    {
        error = "Le moteur audio n'est pas encore prêt.";
        return false;
    }
    auto fresh = std::make_shared<RecordingSession>();
    std::set<std::string> taken;
    for (const auto& t : current.tracks)
    {
        if (! t.armed || t.input.kind == RecordSource::Kind::none)
            continue;
        const auto base = safeName (t.name) + " - " + timeStamp();
        auto name = base;
        for (int i = 2; ! taken.insert (name).second || std::filesystem::exists (toPath (folder) / toPath (name + ".wav")); ++i)
            name = base + " (" + std::to_string (i) + ")";
        auto recorder = std::make_unique<DiskRecorder> (fromPath (toPath (folder) / toPath (name + ".wav")), rate, isMono (t.input) ? 1 : 2);
        if (recorder->hasFailed())
        {
            error = "Impossible d'écrire dans " + folder + ".";
            return false;
        }
        fresh->takes.push_back ({ t.id, t.input, std::move (recorder) });
    }
    if (fresh->takes.empty())
    {
        error = "Choisissez l'entrée d'une piste et armez-la avec son bouton R avant d'enregistrer.";
        return false;
    }
    session    = std::move (fresh);
    finishing  = false;
    recordFrom = position();
    livePeaks.assign (session->takes.size(), {});
    engine.record (session);
    if (! playing)
    {
        playing = true;
        engine.play (current.countIn ? current.bar() : 0.0);
    }
    return true;
}

double StudioController::recordingDelay (RecordSource source) const
{
    // On joue sur ce qu'on entend, donc en retard sur la ligne de temps : d'abord la latence des
    // effets, puis celle de la carte son, estimée à un bloc dans chaque sens.
    const double rate = console.sampleRate();
    const auto latency = console.latency();
    double samples = latency.total();
    if (source.kind == RecordSource::Kind::channel)
        samples += latency.preFader;
    if (source.kind != RecordSource::Kind::bus)
        samples += 2.0 * console.blockSize();
    return rate > 0.0 ? samples / rate : 0.0;
}

void StudioController::finishRecording()
{
    const auto finished = std::exchange (session, nullptr);
    finishing = false;
    livePeaks.clear();
    for (auto& take : finished->takes)
        take.recorder->finish();
    if (! finished->started.load (std::memory_order_acquire))
    {
        std::error_code ignored;
        for (auto& take : finished->takes) // arrêté pendant le décompte : rien à garder
            std::filesystem::remove (toPath (take.recorder->path()), ignored);
        return;
    }

    std::uint64_t dropped = 0;
    edit ("Enregistrement", [&] (StudioProject& p)
    {
        for (auto& take : finished->takes)
        {
            dropped += take.recorder->droppedBlocks();
            StudioClip c;
            c.path   = take.recorder->path();
            c.name   = fromPath (toPath (c.path).stem());
            c.length = take.recorder->seconds();
            c.start  = finished->start.load() - recordingDelay (take.source);
            if (const double early = std::max (recordFrom, 0.0) - c.start; early > 0.0) // rien avant le point de départ
            {
                c.start += early;
                c.offset = early;
                c.length -= early;
            }
            if (c.length <= 0.0)
                continue;
            auto* track = p.track (take.track);
            if (track == nullptr) // piste supprimée entre-temps : la prise n'est pas perdue pour autant
                track = p.addTrack (c.name);
            if (track == nullptr)
                continue;
            p.eraseRange (track->id, c.start, c.end());
            p.addClip (track->id, std::move (c));
        }
    });
    if (dropped > 0)
        message = "Le disque n'a pas suivi : il manque un peu de son dans la prise.";
}

std::vector<StudioController::LiveTake> StudioController::liveTakes() const
{
    std::vector<LiveTake> takes;
    if (session == nullptr || ! session->started.load (std::memory_order_acquire))
        return takes;
    const double rate = std::max (1.0, console.sampleRate());
    for (size_t i = 0; i < session->takes.size(); ++i)
        takes.push_back ({ session->takes[i].track, session->start.load(), session->takes[i].recorder->seconds(), &livePeaks[i], DiskRecorder::kSamplesPerPeak / rate });
    return takes;
}

// --- Sons -----------------------------------------------------------------------------------
void StudioController::import (const std::vector<std::string>& paths, double start, std::uint64_t track)
{
    for (const auto& path : paths)
    {
        auto sound = pool.request (path);
        imports.push_back ({ std::move (sound), start, track });
        track = 0;
    }
}

const Media* StudioController::media (const std::string& path) const
{
    const auto it = sounds.find (path);
    return it == sounds.end() ? nullptr : it->second.get();
}

// --- Export ---------------------------------------------------------------------------------
bool StudioController::startExport (const std::string& path, double from, double to)
{
    if (exporter != nullptr || to <= from)
        return false;
    const double rate = console.sampleRate() > 0.0 ? console.sampleRate() : 48000.0;
    exporter = std::make_unique<StudioExport> (buildPlan(), path, rate, from, to);
    return true;
}

// --- Suivi ----------------------------------------------------------------------------------
void StudioController::pump()
{
    engine.service();
    status = engine.status();
    const bool upToDate = status.commandsDone == engine.commandsSent();
    if (upToDate && status.playing == playing)
        pendingPosition.reset();

    // Imports, dans l'ordre demandé.
    while (! imports.empty() && imports.front().media->state.load (std::memory_order_acquire) != Media::State::loading)
    {
        const auto next = imports.front();
        imports.erase (imports.begin());
        const auto name = fromPath (toPath (next.media->path).stem());
        if (next.media->hasFailed())
        {
            message = name + " : " + next.media->error;
            continue;
        }
        sounds[next.media->path] = next.media;
        edit ("Import", [&] (StudioProject& p)
        {
            auto* track = p.track (next.track);
            if (track == nullptr)
                track = p.addTrack (name);
            if (track == nullptr)
            {
                message = "64 pistes au maximum.";
                return;
            }
            StudioClip c;
            c.path   = next.media->path;
            c.name   = name;
            c.start  = next.start;
            c.length = next.media->audio->seconds();
            p.addClip (track->id, std::move (c));
        });
    }

    // Un son qui finit de charger entre dans le mixage.
    const auto arrived = std::erase_if (awaited, [this] (const std::string& path)
    {
        const auto* m = media (path);
        if (m != nullptr && m->hasFailed())
            message = fromPath (toPath (path).filename()) + " : " + m->error;
        return m == nullptr || m->state.load (std::memory_order_acquire) != Media::State::loading;
    });
    if (arrived > 0)
    {
        ++changes;
        engine.publish (buildPlan());
    }

    if (session != nullptr)
    {
        for (size_t i = 0; i < session->takes.size(); ++i)
        {
            const auto more = session->takes[i].recorder->peaks (livePeaks[i].size());
            livePeaks[i].insert (livePeaks[i].end(), more.begin(), more.end());
            if (session->takes[i].recorder->hasFailed() && ! finishing)
            {
                message = "Écriture impossible : disque plein ou débranché. L'enregistrement s'est arrêté.";
                stop();
            }
        }
        if (finishing && ((upToDate && ! status.recording) || now() > finishBy))
            finishRecording();
    }
}

void StudioController::shutdown()
{
    if (exporter != nullptr)
        exporter->cancel();
    exporter.reset();
    if (session != nullptr)
        finishRecording();
}
} // namespace c1202
