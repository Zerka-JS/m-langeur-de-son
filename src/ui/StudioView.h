// Le studio : transport, pistes, ligne de temps et mixage des pistes.
#pragma once

#include "StudioTracks.h"
#include "control/AppSettings.h"

namespace c1202::ui
{
class StudioView final : public juce::Component, public juce::FileDragAndDropTarget, private juce::ScrollBar::Listener
{
public:
    static constexpr int kMinWidth = 860, kMinHeight = 560;

    StudioView (ConsoleController&, StudioController&, AppSettings&);

    void refresh(); // 60 fois par seconde
    bool handleKey (const juce::KeyPress&);
    std::function<void()> onSettingsChanged;
    // Appelle `next` tout de suite, ou après avoir proposé d'enregistrer un projet modifié.
    void offerToSave (std::function<void()> next);

    void resized() override;
    void paint (juce::Graphics&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;

private:
    struct Clock final : juce::Component // position, en temps et en mesures
    {
        explicit Clock (StudioController& s) : studio (s) {}
        void refresh();
        void paint (juce::Graphics&) override;
        StudioController& studio;
        juce::String time, bars, state;
    };

    void scrollBarMoved (juce::ScrollBar*, double start) override;
    void updateScrollBars();
    void showProjectMenu();
    void showTrackMenu();
    void showSnapMenu();
    void newProject();
    void openProject();
    void loadProject (const juce::File&);
    void saveProject (bool chooseFile, std::function<void()> next = {});
    void exportMix (bool loopOnly);
    void importFiles();
    void toggleRecording();
    void say (const juce::String& text, bool problem = false);
    juce::File projectFile() const;

    ConsoleController& console;
    StudioController& studio;
    AppSettings& settings;
    StudioLayout layout;

    StudioTimeline timeline;
    TrackHeaders headers;
    TrackMixer mixer;
    juce::ScrollBar across { false }, down { true };

    IconButton toStart { IconButton::Icon::toStart, utf8 ("Retour au début (Début)") }, stop { IconButton::Icon::stop, utf8 ("Arrêt (Espace)") },
        play { IconButton::Icon::play, "Lecture (Espace)", colour::ledGreen }, record { IconButton::Icon::record, utf8 ("Enregistrer les pistes armées (R)"), colour::ledRed },
        loop { IconButton::Icon::loop, "Boucle (L)", colour::ledGreen }, metronome { IconButton::Icon::metronome, utf8 ("Métronome, dans le retour USB (C)") },
        undo { IconButton::Icon::undo, "Annuler (Ctrl+Z)" }, redo { IconButton::Icon::redo, utf8 ("Rétablir (Ctrl+Y)") },
        cut { IconButton::Icon::scissors, utf8 ("Couper à la tête de lecture (S)") },
        zoomOut { IconButton::Icon::zoomOut, utf8 ("Dézoomer (Ctrl+molette)") }, zoomIn { IconButton::Icon::zoomIn, "Zoomer (Ctrl+molette)" };
    juce::TextButton project, import { "Importer..." }, addTrack { utf8 ("+ Piste  ▾") }, snap, fit { "Tout voir" }, countIn { utf8 ("Décompte") }, showMixer { "Mixage" }, meterButton;
    juce::Label tempo, message;
    Clock clock;

    std::unique_ptr<juce::FileChooser> chooser;
    StudioProject saved; // tel que sur le disque
    std::uint32_t checkedRevision = 0;
    bool dirty = false, mixerShown = true;
    std::string messageText;
    juce::uint32 messageUntil = 0;
};
} // namespace c1202::ui
