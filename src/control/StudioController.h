// Pilote le studio, sur le thread de messages : projet et annulation, transport, import, prises,
// export. L'interface ne parle qu'à lui.
#pragma once

#include "MediaPool.h"
#include "core/dsp/ConsoleEngine.h"
#include "core/studio/StudioExport.h"

#include <deque>
#include <unordered_map>
#include <utility>

namespace c1202
{
class StudioController
{
public:
    StudioController (StudioEngine&, const ConsoleEngine&, MediaPool&, std::string recordingFolder);

    // --- Projet -----------------------------------------------------------------------------
    const StudioProject& project() const noexcept { return current; }

    // Seule façon de modifier le projet. `merge` : deux modifications de suite portant la même clé
    // (un fader qu'on glisse) ne font qu'une étape d'annulation. Une clé qui commence par « geste »
    // est propre à un geste de souris : elle fusionne même après une longue pause.
    template <typename Change> void edit (const std::string& what, Change&& change, const std::string& merge = {})
    {
        remember (what, merge);
        change (current);
        changed();
    }
    // Réglages de travail (boucle, métronome, piste armée...) : rien à annuler.
    template <typename Change> void adjust (Change&& change)
    {
        change (current);
        changed();
    }
    bool canUndo() const noexcept { return ! undoStack.empty(); }
    bool canRedo() const noexcept { return ! redoStack.empty(); }
    std::string undoLabel() const { return undoStack.empty() ? std::string() : undoStack.back().what; }
    std::string redoLabel() const { return redoStack.empty() ? std::string() : redoStack.back().what; }
    void undo();
    void redo();
    void open (StudioProject); // remplace tout, sans annulation possible

    std::uint32_t revision() const noexcept { return changes; } // l'affichage se redessine quand elle bouge

    // --- Transport --------------------------------------------------------------------------
    void play();
    void stop(); // termine aussi l'enregistrement
    void togglePlay() { isPlaying() ? stop() : play(); }
    void seek (double seconds);
    double position() const { return pendingPosition.value_or (status.positionNow()); }
    bool isPlaying() const noexcept { return playing; }
    bool isCountingIn() const noexcept { return status.countingIn; }

    // --- Enregistrement ---------------------------------------------------------------------
    bool startRecording (std::string& error);
    bool isRecording() const noexcept { return session != nullptr; }
    struct LiveTake { std::uint64_t track = 0; double start = 0.0, length = 0.0; const std::vector<float>* peaks = nullptr; double secondsPerPeak = 0.0; };
    std::vector<LiveTake> liveTakes() const;

    // --- Sons -------------------------------------------------------------------------------
    // Chaque fichier va sur sa propre piste, comme des pistes séparées à mixer. `track` : le premier s'y pose.
    void import (const std::vector<std::string>& paths, double start, std::uint64_t track = 0);
    int pendingImports() const noexcept { return (int) imports.size(); }
    const Media* media (const std::string& path) const;

    // --- Export -----------------------------------------------------------------------------
    bool startExport (const std::string& path, double from, double to);
    StudioExport* exporting() const noexcept { return exporter.get(); }
    void clearExport() { exporter.reset(); }

    StereoLevel readTrackLevel (int slot) { return engine.readTrackLevel (slot); }
    std::string takeMessage() { return std::exchange (message, {}); } // à montrer à l'utilisateur, ou vide

    void pump();     // à appeler 30 à 60 fois par seconde
    void shutdown(); // audio arrêté : garde la prise en cours

private:
    struct Step { std::string what, merge; StudioProject before; double time = 0.0; };
    struct Import { std::shared_ptr<const Media> media; double start = 0.0; std::uint64_t track = 0; };

    void remember (const std::string& what, const std::string& merge);
    void changed();
    void restore (std::deque<Step>& from, std::deque<Step>& to);
    std::unique_ptr<StudioPlan> buildPlan() const;
    void finishRecording();
    double recordingDelay (RecordSource) const;

    StudioEngine& engine;
    const ConsoleEngine& console;
    MediaPool& pool;
    const std::string folder;

    StudioProject current;
    std::deque<Step> undoStack, redoStack;
    std::uint32_t changes = 0;
    std::unordered_map<std::string, std::shared_ptr<const Media>> sounds; // tous ceux du projet ouvert
    std::vector<std::string> awaited; // demandés, pas encore dans le plan
    std::vector<Import> imports;

    TransportStatus status;
    std::optional<double> pendingPosition; // demandée, pas encore atteinte par l'audio
    bool playing = false;
    std::shared_ptr<RecordingSession> session;
    double recordFrom = 0.0, finishBy = 0.0;
    bool finishing = false;
    std::vector<std::vector<float>> livePeaks;
    std::unique_ptr<StudioExport> exporter;
    std::string message;
};
} // namespace c1202
