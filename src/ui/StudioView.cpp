#include "StudioView.h"

#include "host/AudioFiles.h"

namespace c1202::ui
{
namespace
{
constexpr int kTransport = 46, kTools = 32, kScroll = 12;
constexpr const char* kExtension = ".c1202studio";

juce::File documents()
{
    for (const auto place : { juce::File::userDocumentsDirectory, juce::File::userHomeDirectory })
        if (const auto f = juce::File::getSpecialLocation (place); f.isDirectory())
            return f;
    return {};
}
} // namespace

// --- Position -------------------------------------------------------------------------------
void StudioView::Clock::refresh()
{
    const auto& p = studio.project();
    const double position = studio.position();
    const auto beats = (juce::int64) std::floor (position / p.beat() + 1.0e-6);
    const auto newTime  = formatTime (position, 2);
    const auto newBars  = juce::String (beats / p.beatsPerBar + 1) + "." + juce::String (beats % p.beatsPerBar + 1);
    const auto newState = studio.isCountingIn() ? utf8 ("DÉCOMPTE") : studio.isRecording() ? juce::String ("ENREGISTREMENT") : juce::String();
    if (newTime != time || newBars != bars || newState != state)
    {
        time  = newTime;
        bars  = newBars;
        state = newState;
        repaint();
    }
}

void StudioView::Clock::paint (juce::Graphics& g)
{
    auto area = getLocalBounds();
    g.setColour (juce::Colour (0xff0f1113));
    g.fillRoundedRectangle (area.toFloat(), 4.0f);
    if (state.isNotEmpty())
    {
        g.setColour (colour::ledRed);
        g.setFont (font (9.5f, true));
        g.drawText (state, area.removeFromBottom (11), juce::Justification::centred);
    }
    g.setColour (state.isEmpty() ? juce::Colour (0xff8fe3ff) : colour::ledRed.brighter (0.4f));
    g.setFont (font (22.0f, true));
    g.drawText (time, area.removeFromLeft (area.getWidth() * 6 / 10), juce::Justification::centred);
    g.setFont (font (17.0f, true));
    g.setColour (colour::silkscreen);
    g.drawText (bars, area, juce::Justification::centred);
}

// --- Construction ---------------------------------------------------------------------------
StudioView::StudioView (ConsoleController& c, StudioController& s, AppSettings& a)
    : console (c), studio (s), settings (a), timeline (s, layout), headers (c, s, layout), mixer (c, s, layout), clock (s)
{
    if (projectFile().existsAsFile())
        if (const auto disk = studio::fromJson (projectFile().loadFileAsString().toStdString(), projectFile().getParentDirectory().getFullPathName().toStdString()); disk.project)
            saved = *disk.project;

    headers.meterOf   = [this] (int slot) { return mixer.level (slot); };
    timeline.onImport = [this] { importFiles(); };
    toStart.onClick   = [this] { studio.seek (0.0); layout.left = 0.0; ++layout.version; };
    stop.onClick      = [this] { studio.stop(); };
    play.onClick      = [this] { studio.play(); };
    record.onClick    = [this] { toggleRecording(); };
    loop.onClick      = [this] { studio.adjust ([] (StudioProject& p) { p.looping = ! p.looping; }); };
    metronome.onClick = [this] { studio.adjust ([] (StudioProject& p) { p.metronome = ! p.metronome; }); };
    countIn.setTooltip (utf8 ("Une mesure de métronome avant l'enregistrement"));
    countIn.onClick   = [this] { studio.adjust ([] (StudioProject& p) { p.countIn = ! p.countIn; }); };
    undo.onClick      = [this] { studio.undo(); };
    redo.onClick      = [this] { studio.redo(); };
    cut.onClick       = [this] { timeline.split(); };
    zoomIn.onClick    = [this] { timeline.zoomAround (std::max (0.0f, (float) ((studio.position() - layout.left) * layout.pixelsPerSecond)), 1.5); };
    zoomOut.onClick   = [this] { timeline.zoomAround (0.0f, 1.0 / 1.5); };
    fit.setTooltip ("Afficher tout le projet (F)");
    fit.onClick       = [this] { timeline.showAll(); };
    project.onClick   = [this] { showProjectMenu(); };
    import.setTooltip (utf8 ("Ajouter des fichiers audio à la tête de lecture, chacun sur sa piste (Ctrl+I)"));
    import.onClick    = [this] { importFiles(); };
    addTrack.onClick  = [this] { showTrackMenu(); };
    snap.setTooltip (utf8 ("Magnétisme : sur quoi se calent les clips. Ctrl en glissant : sans magnétisme."));
    snap.onClick      = [this] { showSnapMenu(); };
    showMixer.setTooltip ("Afficher ou cacher le mixage des pistes (M)");
    showMixer.onClick = [this] { mixerShown = ! mixerShown; resized(); };
    meterButton.setTooltip ("Temps par mesure");
    meterButton.onClick = [this]
    {
        juce::PopupMenu menu;
        for (const int beats : { 2, 3, 4, 5, 6, 7 })
            menu.addItem (juce::String (beats) + "/4", true, studio.project().beatsPerBar == beats, [this, beats] { studio.edit ("Mesure", [beats] (StudioProject& p) { p.beatsPerBar = beats; }); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (meterButton));
    };
    tempo.setEditable (true);
    tempo.setFont (font (15.0f, true));
    tempo.setJustificationType (juce::Justification::centred);
    tempo.setColour (juce::Label::backgroundColourId, juce::Colour (0xff0f1113));
    tempo.setTooltip (utf8 ("Tempo du projet : cliquer pour le saisir. Les fichiers gardent leur vitesse."));
    tempo.onTextChange = [this]
    {
        if (const double bpm = tempo.getText().replaceCharacter (',', '.').retainCharacters ("0123456789.").getDoubleValue(); bpm >= 30.0 && bpm <= 300.0)
            studio.edit ("Tempo", [bpm] (StudioProject& p) { p.bpm = bpm; });
        ++layout.version;
    };
    message.setFont (font (12.5f));
    message.setMinimumHorizontalScale (0.7f);
    across.setAutoHide (false);
    down.setAutoHide (false);
    across.addListener (this);
    down.addListener (this);

    for (auto* child : std::initializer_list<juce::Component*> { &timeline, &headers, &mixer, &across, &down, &toStart, &stop, &play, &record, &loop, &metronome, &countIn, &undo, &redo, &cut,
                                                                 &zoomOut, &zoomIn, &fit, &project, &import, &addTrack, &snap, &showMixer, &meterButton, &tempo, &message, &clock })
        addAndMakeVisible (child);
}

// --- Suivi ----------------------------------------------------------------------------------
void StudioView::refresh()
{
    const auto& p = studio.project();
    if (checkedRevision != studio.revision())
    {
        checkedRevision = studio.revision();
        dirty = ! (p == saved);
        const auto name = (projectFile() != juce::File() ? projectFile().getFileNameWithoutExtension() : utf8 ("Projet sans nom")) + (dirty ? utf8 (" •") : juce::String());
        project.setButtonText (name + utf8 ("  ▾"));
        project.setTooltip (dirty ? utf8 ("Modifications pas encore enregistrées dans un fichier de projet") : juce::String());
        loop.setCurrent (p.looping);
        metronome.setCurrent (p.metronome);
        countIn.setToggleState (p.countIn, juce::dontSendNotification);
        meterButton.setButtonText (juce::String (p.beatsPerBar) + "/4");
        undo.setEnabled (studio.canUndo());
        redo.setEnabled (studio.canRedo());
        undo.setTooltip ("Annuler (Ctrl+Z) " + utf8 (studio.undoLabel()));
        redo.setTooltip (utf8 ("Rétablir (Ctrl+Y) ") + utf8 (studio.redoLabel()));
        if (! tempo.isBeingEdited())
            tempo.setText (juce::String (p.bpm, p.bpm == std::round (p.bpm) ? 0 : 1) + " BPM", juce::dontSendNotification);
    }
    static constexpr std::array<const char*, 5> kSnapNames { "Libre", "Mesure", "Temps", "1/2 temps", "1/4 temps" };
    if (const auto text = juce::String (kSnapNames[(size_t) layout.snap]) + utf8 (" ▾"); snap.getButtonText() != text)
        snap.setButtonText (text);
    showMixer.setToggleState (mixerShown, juce::dontSendNotification);
    play.setCurrent (studio.isPlaying());
    record.setCurrent (studio.isRecording());
    clock.refresh();
    timeline.refresh();
    mixer.readMeters();
    headers.refresh();
    if (mixerShown)
        mixer.refresh();
    updateScrollBars();

    // Une seule ligne d'information : export, imports, puis le dernier message.
    if (const auto text = studio.takeMessage(); ! text.empty())
        say (utf8 (text), true);
    if (auto* e = studio.exporting())
    {
        if (e->isFinished())
        {
            const auto name = juce::File (utf8 (e->path())).getFileName();
            if (! e->succeeded())
                say (utf8 ("Export impossible : ") + name, true);
            else if (e->peak() > 1.0f)
                say (name + utf8 (" créé, mais il sature de ") + juce::String (gainToDb (e->peak()), 1) + utf8 (" dB : baissez un peu les pistes et recommencez."), true);
            else
                say (utf8 ("Export terminé : ") + name + utf8 ("  (crête ") + juce::String (gainToDb (e->peak()), 1) + " dB)");
            studio.clearExport();
        }
        else
            say ("Export : " + juce::String (juce::roundToInt (e->progress() * 100.0f)) + " %");
    }
    else if (studio.pendingImports() > 0)
        say (utf8 ("Import : encore ") + juce::String (studio.pendingImports()) + " fichier(s)...");
    if (messageUntil != 0 && juce::Time::getMillisecondCounter() > messageUntil)
        say ({});
}

void StudioView::say (const juce::String& text, bool problem)
{
    messageUntil = text.isEmpty() ? 0 : juce::Time::getMillisecondCounter() + (problem ? 12000u : 5000u);
    message.setColour (juce::Label::textColourId, problem ? colour::ledYellow : colour::dim);
    message.setText (text, juce::dontSendNotification);
    message.setTooltip (text);
}

void StudioView::updateScrollBars()
{
    const double visible = timeline.getWidth() / layout.pixelsPerSecond;
    across.setRangeLimits (0.0, std::max (layout.left + visible, studio.project().end() + visible * 0.5), juce::dontSendNotification);
    across.setCurrentRange (layout.left, visible, juce::dontSendNotification);
    const int total = StudioLayout::totalHeight (studio.project()), shown = timeline.getHeight() - StudioLayout::kRulerHeight;
    if (const int highest = std::max (0, total - shown); layout.top > highest)
    {
        layout.top = highest;
        ++layout.version;
    }
    down.setRangeLimits (0.0, std::max (total, shown), juce::dontSendNotification);
    down.setCurrentRange (layout.top, shown, juce::dontSendNotification);
}

void StudioView::scrollBarMoved (juce::ScrollBar* bar, double start)
{
    if (bar == &across)
        layout.left = start;
    else
        layout.top = juce::roundToInt (start);
    ++layout.version;
}

bool StudioView::handleKey (const juce::KeyPress& key)
{
    using juce::KeyPress;
    if (timeline.isDragging() && key != KeyPress (KeyPress::spaceKey))
        return true; // annuler ou supprimer ce que la souris tient n'aurait pas de sens
    const auto ctrl = [&key] (int code) { return key == KeyPress (code, juce::ModifierKeys::commandModifier, 0); };
    const auto plain = [&key] (int code) { return key == KeyPress (code); };
    if (plain (KeyPress::spaceKey))        studio.togglePlay();
    else if (plain ('r'))                  toggleRecording();
    else if (plain (KeyPress::homeKey))    toStart.onClick();
    else if (plain ('l'))                  loop.onClick();
    else if (plain ('c'))                  metronome.onClick();
    else if (plain ('s'))                  timeline.split();
    else if (plain ('m'))                  showMixer.onClick();
    else if (plain ('f'))                  timeline.showAll();
    else if (plain (KeyPress::deleteKey) || plain (KeyPress::backspaceKey)) timeline.removeSelected();
    else if (ctrl ('z'))                   studio.undo();
    else if (ctrl ('y') || key == KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)) studio.redo();
    else if (ctrl ('d'))                   timeline.duplicate();
    else if (ctrl ('c'))                   timeline.copy();
    else if (ctrl ('v'))                   timeline.paste();
    else if (ctrl ('a'))                   timeline.selectAll();
    else if (ctrl ('i'))                   importFiles();
    // Ici, on travaille sur le projet ; la scène de la console garde son menu.
    else if (ctrl ('s'))                   saveProject (false);
    else if (key == KeyPress ('s', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)) saveProject (true);
    else if (ctrl ('o'))                   offerToSave ([this] { openProject(); });
    else if (ctrl ('n'))                   offerToSave ([this] { newProject(); });
    else return false;
    return true;
}

void StudioView::toggleRecording()
{
    if (studio.isRecording())
        return studio.stop();
    std::string error;
    if (! studio.startRecording (error))
        return say (utf8 (error), true);
    int y = 0; // la première piste armée se montre
    for (const auto& t : studio.project().tracks)
    {
        const int bottom = y + StudioLayout::heightOf (t);
        if (t.armed)
        {
            layout.top = juce::jlimit (std::max (0, bottom - (timeline.getHeight() - StudioLayout::kRulerHeight)), std::max (0, y), layout.top);
            ++layout.version;
            break;
        }
        y = bottom;
    }
}

// --- Menus ----------------------------------------------------------------------------------
void StudioView::showProjectMenu()
{
    juce::PopupMenu menu;
    menu.addItem ("Nouveau projet   Ctrl+N", [this] { offerToSave ([this] { newProject(); }); });
    menu.addItem ("Ouvrir...   Ctrl+O", [this] { offerToSave ([this] { openProject(); }); });
    menu.addSeparator();
    menu.addItem ("Enregistrer le projet   Ctrl+S", [this] { saveProject (false); });
    menu.addItem ("Enregistrer le projet sous...", [this] { saveProject (true); });
    menu.addSeparator();
    const bool idle = studio.exporting() == nullptr && studio.project().end() > 0.0;
    menu.addItem ("Exporter le mixage en WAV...", idle, false, [this] { exportMix (false); });
    menu.addItem ("Exporter la boucle en WAV...", idle, false, [this] { exportMix (true); });
    if (auto* e = studio.exporting())
        menu.addItem ("Annuler l'export en cours", [e] { e->cancel(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (project));
}

void StudioView::showTrackMenu()
{
    juce::PopupMenu menu;
    const auto add = [this] (const juce::String& name, RecordSource source)
    {
        bool added = false;
        studio.edit ("Ajouter une piste", [&] (StudioProject& p)
        {
            if (auto* t = p.addTrack (name.toStdString()))
            {
                t->input     = source;
                t->armed     = source.kind != RecordSource::Kind::none;
                layout.track = t->id;
                added = true;
            }
        });
        if (! added)
            say ("64 pistes au maximum.", true);
        layout.top = StudioLayout::totalHeight (studio.project()); // ramené à la fin par la barre de défilement
        ++layout.version;
    };
    menu.addItem ("Piste vide", [this, add] { add ("Piste " + juce::String ((int) studio.project().tracks.size() + 1), {}); });
    menu.addSubMenu (utf8 ("Piste d'enregistrement, déjà armée"), recordSourceMenu (console, { RecordSource::Kind::bus, -1 }, [this, add] (RecordSource s)
    {
        add (s.kind == RecordSource::Kind::none ? "Piste " + juce::String ((int) studio.project().tracks.size() + 1) : recordSourceName (console, s).replaceCharacter ('/', '-'), s);
    }));
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addTrack));
}

void StudioView::showSnapMenu()
{
    using Snap = StudioLayout::Snap;
    juce::PopupMenu menu;
    const auto add = [&] (const char* text, Snap s) { menu.addItem (utf8 (text), true, layout.snap == s, [this, s] { layout.snap = s; }); };
    add ("Libre", Snap::off);
    add ("À la mesure", Snap::bar);
    add ("Au temps", Snap::beat);
    add ("Au demi-temps", Snap::half);
    add ("Au quart de temps", Snap::quarter);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (snap));
}

// --- Fichiers -------------------------------------------------------------------------------
juce::File StudioView::projectFile() const { return juce::File::isAbsolutePath (utf8 (settings.studioProject)) ? juce::File (utf8 (settings.studioProject)) : juce::File(); }

void StudioView::offerToSave (std::function<void()> next)
{
    if (studio.isRecording())
        return say (utf8 ("Arrêtez d'abord l'enregistrement."), true);
    if (studio.project() == saved || studio.project().tracks.empty())
        return next();
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle ("Projet du studio")
                                      .withMessage ("Enregistrer d'abord le projet en cours ?")
                                      .withButton ("Enregistrer", 1).withButton ("Ne pas enregistrer", 2).withButton ("Annuler", 0).withAssociatedComponent (this),
                                  [safe = SafePointer (this), next] (int result)
                                  {
                                      if (safe == nullptr)
                                          return;
                                      if (result == 1)
                                          safe->saveProject (false, next);
                                      else if (result == 2)
                                          next();
                                  });
}

void StudioView::newProject()
{
    settings.studioProject.clear();
    saved = {};
    studio.open ({});
    layout = {};
    if (onSettingsChanged)
        onSettingsChanged();
}

void StudioView::openProject()
{
    chooser = std::make_unique<juce::FileChooser> ("Ouvrir un projet", projectFile() != juce::File() ? projectFile() : documents(), juce::String ("*") + kExtension);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
    {
        if (c.getResult() != juce::File())
            loadProject (c.getResult());
    });
}

void StudioView::loadProject (const juce::File& file)
{
    const auto disk = studio::fromJson (file.loadFileAsString().toStdString(), file.getParentDirectory().getFullPathName().toStdString());
    if (! disk.project)
        return say (file.getFileName() + " : " + utf8 (disk.error), true);
    settings.studioProject = file.getFullPathName().toStdString();
    saved = *disk.project;
    studio.open (*disk.project);
    const auto kept = layout.snap;
    layout = {};
    layout.snap = kept;
    timeline.showAll();
    if (onSettingsChanged)
        onSettingsChanged();
}

void StudioView::saveProject (bool chooseFile, std::function<void()> next)
{
    const auto write = [this, next] (const juce::File& file)
    {
        const auto name = file.getFileNameWithoutExtension().toStdString();
        studio.adjust ([&] (StudioProject& p) { p.name = name; });
        const auto text = studio::toJson (studio.project(), file.getParentDirectory().getFullPathName().toStdString());
        if (! file.replaceWithText (utf8 (text), false, false, "\n"))
            return say (utf8 ("Impossible d'écrire ") + file.getFullPathName(), true);
        settings.studioProject = file.getFullPathName().toStdString();
        saved = studio.project();
        checkedRevision = studio.revision() - 1;
        say (utf8 ("Projet enregistré : ") + file.getFileName());
        if (onSettingsChanged)
            onSettingsChanged();
        if (next)
            next();
    };
    if (! chooseFile && projectFile() != juce::File())
        return write (projectFile());
    chooser = std::make_unique<juce::FileChooser> ("Enregistrer le projet", projectFile() != juce::File() ? projectFile() : documents().getChildFile (juce::String ("Mon projet") + kExtension), juce::String ("*") + kExtension);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting, [write] (const juce::FileChooser& c)
    {
        if (c.getResult() != juce::File())
            write (c.getResult().withFileExtension (kExtension));
    });
}

void StudioView::exportMix (bool loopOnly)
{
    const auto& p = studio.project();
    const auto name = (projectFile() != juce::File() ? projectFile().getFileNameWithoutExtension() : juce::String ("Mixage")) + (loopOnly ? " (boucle)" : "") + ".wav";
    const auto folder = projectFile() != juce::File() ? projectFile().getParentDirectory() : documents();
    chooser = std::make_unique<juce::FileChooser> ("Exporter le mixage", folder.getChildFile (name), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, from = loopOnly ? p.loopStart : 0.0, to = loopOnly ? p.loopEnd : p.end()] (const juce::FileChooser& c)
                          {
                              if (c.getResult() == juce::File())
                                  return;
                              const auto file = c.getResult().withFileExtension ("wav");
                              // Un clip lit peut-être ce fichier : il est en mémoire, mais on ne détruit pas une source.
                              for (const auto& t : studio.project().tracks)
                                  for (const auto& k : t.clips)
                                      if (juce::File (utf8 (k.path)) == file)
                                          return say (utf8 ("Ce fichier sert dans le projet : choisissez un autre nom."), true);
                              studio.startExport (file.getFullPathName().toStdString(), from, to);
                          });
}

void StudioView::importFiles()
{
    chooser = std::make_unique<juce::FileChooser> ("Importer des fichiers audio", juce::File::getSpecialLocation (juce::File::userMusicDirectory), audiofiles::wildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems, [this] (const juce::FileChooser& c)
    {
        std::vector<std::string> paths;
        for (const auto& f : c.getResults())
            paths.push_back (f.getFullPathName().toStdString());
        studio.import (paths, studio.position());
    });
}

bool StudioView::isInterestedInFileDrag (const juce::StringArray& files)
{
    return std::any_of (files.begin(), files.end(), [] (const juce::String& f) { return f.endsWithIgnoreCase (kExtension) || audiofiles::canRead (juce::File (f)); });
}

void StudioView::filesDropped (const juce::StringArray& files, int x, int y)
{
    if (files.size() == 1 && files[0].endsWithIgnoreCase (kExtension))
        return offerToSave ([this, file = juce::File (files[0])] { loadProject (file); });
    std::vector<std::string> paths;
    for (const auto& f : files)
        if (audiofiles::canRead (juce::File (f)))
            paths.push_back (f.toStdString());
    const auto at = timeline.getLocalPoint (this, juce::Point<int> (x, y)).toFloat();
    const bool onTimeline = timeline.getLocalBounds().toFloat().contains (at);
    // Des pistes séparées d'un même morceau vont toutes au même instant : le début, si le projet est vide.
    const double time = onTimeline && studio.project().end() > 0.0 ? layout.snapped (studio.project(), std::max (0.0, timeline.timeAt (at.x))) : 0.0;
    studio.import (paths, time, onTimeline ? timeline.trackAt (at.y) : 0);
}

// --- Disposition ----------------------------------------------------------------------------
void StudioView::resized()
{
    auto area = getLocalBounds();
    auto bar  = area.removeFromTop (kTransport).reduced (6, 5);
    const auto put = [] (juce::Rectangle<int>& from, juce::Component& c, int w) { c.setBounds (from.removeFromLeft (w).reduced (1, 0)); };
    clock.setBounds (bar.removeFromRight (204));
    bar.removeFromRight (6);
    tempo.setBounds (bar.removeFromRight (84).reduced (1, 3));
    meterButton.setBounds (bar.removeFromRight (40).reduced (1, 3));
    for (auto* b : { &toStart, &stop, &play, &record })
        put (bar, *b, 48);
    bar.removeFromLeft (10);
    put (bar, loop, 40);
    put (bar, metronome, 40);
    put (bar, countIn, 78);

    auto tools = area.removeFromTop (kTools).reduced (6, 3);
    put (tools, project, 170);
    put (tools, import, 80);
    put (tools, addTrack, 78);
    tools.removeFromLeft (8);
    for (auto* b : { &undo, &redo, &cut })
        put (tools, *b, 30);
    tools.removeFromLeft (8);
    showMixer.setBounds (tools.removeFromRight (70).reduced (1, 0));
    fit.setBounds (tools.removeFromRight (70).reduced (1, 0));
    zoomIn.setBounds (tools.removeFromRight (28).reduced (1, 0));
    zoomOut.setBounds (tools.removeFromRight (28).reduced (1, 0));
    snap.setBounds (tools.removeFromRight (92).reduced (1, 0));
    message.setBounds (tools.reduced (4, 0));

    mixer.setVisible (mixerShown);
    if (mixerShown)
    {
        mixer.setBounds (area.removeFromBottom (std::min (TrackMixer::kHeight, area.getHeight() / 2)));
        area.removeFromBottom (2);
    }
    auto bottom = area.removeFromBottom (kScroll);
    down.setBounds (area.removeFromRight (kScroll).withTrimmedTop (StudioLayout::kRulerHeight));
    headers.setBounds (area.removeFromLeft (TrackHeaders::kWidth).withTrimmedTop (StudioLayout::kRulerHeight));
    across.setBounds (bottom.withTrimmedLeft (TrackHeaders::kWidth).withTrimmedRight (kScroll));
    timeline.setBounds (area);
}

void StudioView::paint (juce::Graphics& g) { g.fillAll (colour::section); }
} // namespace c1202::ui
