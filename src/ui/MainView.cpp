#include "MainView.h"

#include "core/model/SceneSerializer.h"

namespace c1202::ui
{
namespace
{
constexpr int kToolbarHeight = 40, kStatusHeight = 26, kRackMinWidth = 380;
constexpr float kSideShare = 0.32f; // part de la largeur donnée au mélangeur latéral

// Fenêtre annexe dont la croix se contente de prévenir.
struct ToolWindow final : juce::DocumentWindow
{
    ToolWindow (const juce::String& title, std::function<void()> closed)
        : juce::DocumentWindow (title, colour::chassis, juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton), onClose (std::move (closed))
    {
        setUsingNativeTitleBar (true);
    }
    void closeButtonPressed() override { juce::MessageManager::callAsync (onClose); } // pas pendant son propre rappel
    bool keyPressed (const juce::KeyPress& key) override { return onKey != nullptr && onKey (key); }
    std::function<void()> onClose;
    std::function<bool (const juce::KeyPress&)> onKey; // raccourcis de la fenêtre principale
};

void showMessage (const juce::String& title, const juce::String& text)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle (title).withMessage (text).withButton ("OK", 0), nullptr);
}
} // namespace

class MainView::RackWindow final
{
public:
    RackWindow (RackView& rack, std::function<void()> closed, std::function<bool (const juce::KeyPress&)> onKey)
        : window (utf8 ("Rack d'effets — Console 1202"), std::move (closed))
    {
        window.onKey = std::move (onKey);
        window.setContentNonOwned (&rack, false);
        window.setResizable (true, false);
        window.setResizeLimits (kRackMinWidth, 300, 1200, 2000);
        window.centreWithSize (460, 720);
        window.setVisible (true);
    }
    ~RackWindow() { window.clearContentComponent(); }
    void toFront() { window.toFront (true); }

private:
    ToolWindow window;
};

// --- Surface de la console ------------------------------------------------------------------
void MainView::ConsoleSurface::addAll()
{
    for (auto& s : strips)
        addAndMakeVisible (*s);
    addAndMakeVisible (*master);
    setSize ((int) strips.size() * ChannelStrip::kWidth + MasterSection::kWidth, kHeight);
}

void MainView::ConsoleSurface::resized()
{
    auto area = getLocalBounds();
    for (auto& s : strips)
        s->setBounds (area.removeFromLeft (ChannelStrip::kWidth));
    master->setBounds (area);
}

void MainView::ConsoleSurface::paint (juce::Graphics& g) { g.fillAll (colour::chassis); }

// --- Barre d'état ---------------------------------------------------------------------------
void MainView::StatusBar::paint (juce::Graphics& g)
{
    g.fillAll (colour::groove);
    const auto& s = console.status();
    auto area = getLocalBounds().reduced (10, 0);

    const auto tint = s.state == RouterState::running ? colour::ledGreen : s.state == RouterState::connectedNoAudio || s.state == RouterState::connecting ? colour::ledYellow : colour::ledRed;
    g.setColour (tint);
    g.fillEllipse (area.removeFromLeft (14).toFloat().withSizeKeepingCentre (9.0f, 9.0f));
    area.removeFromLeft (4);

    juce::String text = utf8 (s.engineName);
    if (! s.engineVersion.empty())
        text << " " << utf8 (s.engineVersion);
    if (s.state != RouterState::running)
        text << (text.isEmpty() ? "" : utf8 ("  ·  ")) << utf8 (s.message);

    juce::String figures;
    if (s.state == RouterState::running)
    {
        const auto delay = console.voiceDelay (console.state().master.mainBus);
        figures << juce::String (s.sampleRate / 1000.0, 1) << " kHz  /  " << s.blockSize << "  " << utf8 ("·  retour de la voix ") << formatMs (delay.totalMs())
                << (delay.effectsMs > 0.0 ? " (effets " + juce::String (delay.effectsMs, 1) + ")" : juce::String()) << utf8 ("  ·  CPU ")
                << juce::String (console.engine().cpuLoad() * 100.0f, 1) << utf8 (" %  ·  décrochages ") << juce::String (s.xruns);
    }
    g.setFont (font (12.5f));
    g.setColour (colour::silkscreen);
    g.drawText (figures, area.removeFromRight (540), juce::Justification::centredRight);
    g.setColour (colour::dim);
    if (! s.licenseNotice.empty() && getWidth() > 1100)
        text << utf8 ("  ·  ") << utf8 (s.licenseNotice);
    g.drawText (text, area, juce::Justification::centredLeft, true);
}

// --- Vue principale -------------------------------------------------------------------------
MainView::MainView (ConsoleController& c, StudioController& st, DjController& d, PluginHost& h, PluginWindows& w, AppSettings& s, HeadphoneLibrary& hl, const juce::File& djRecordings)
    : console (c), studio (st), dj (d), host (h), settings (s), headphones (hl), mixer (c, h, w), studioView (c, st, s), djView (c, d, djRecordings), sideMixer (c, st, d), rack (c, h, w),
      statusBar (c), diagnostic (c),
      studioButton ("STUDIO", utf8 ("Pistes, enregistrement et mixage. Le mélangeur reste sur le côté ; un second clic revient au mixeur."), colour::ledYellow),
      djButton ("PLATINES DJ", utf8 ("Deux platines pour mixer vos morceaux. Le mélangeur reste sur le côté ; un second clic revient au mixeur."), juce::Colour (0xffff8d3f)),
      panicButton ("COUPER TOUT", utf8 ("Urgence (F12) : coupe toutes les sorties. Un second clic remet chaque sortie comme avant."), colour::ledRed)
{
    // Toutes les fenêtres (plugins exclus) partagent le même style.
    juce::LookAndFeel::setDefaultLookAndFeel (&theme);

    for (int i = 0; i < spec::kNumChannels; ++i)
    {
        surface.strips.push_back (std::make_unique<ChannelStrip> (console, i));
        surface.strips.back()->onOpenRack = [this] (RackId id) { openRack (id); };
    }
    surface.master = std::make_unique<MasterSection> (console);
    surface.master->onOpenRack = [this] (RackId id) { openRack (id); };
    surface.addAll();
    mixer.onOpenRack       = [this] (RackId id) { openRack (id); };
    mixer.onReloadPlugins  = [this] { reloadPlugins(); };
    mixer.onOpenTiming     = [this] { openTiming(); };
    mixer.onOpenEq         = [this] (int bus) { openEq (bus); };
    mixer.onToggleEq       = [this] (int bus)
    {
        auto eq  = settings.outputEq[(size_t) bus];
        eq.eq.on = ! eq.eq.on;
        setOutputEq (bus, std::move (eq));
    };
    for (size_t b = 0; b < settings.outputEq.size(); ++b)
        console.setOutputEq ((int) b, settings.outputEq[b].eq);

    sceneButton.onClick     = [this] { showSceneMenu(); };
    settingsButton.onClick  = [this] { showSettingsMenu(); };
    mixerButton.onClick     = [this] { show (MainMode::mixer); };
    consoleButton.onClick   = [this] { show (MainMode::console); };
    studioButton.onEdit     = [this] (bool on) { show (on ? MainMode::studio : MainMode::mixer); };
    djButton.onEdit         = [this] (bool on) { show (on ? MainMode::dj : MainMode::mixer); };
    panicButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff8c2b25));
    panicButton.onEdit      = [this] (bool on) { console.setPanic (on); };
    studioView.onSettingsChanged = [this] { if (onSettingsChanged) onSettingsChanged(); };
    rackButton.setTooltip (utf8 ("Chaîne par chaîne : ordre, parallèle, dry/wet, CPU et latence"));
    rackButton.onClick      = [this] { settings.rackShown = ! settings.rackShown; applyLayout(); };
    rack.onToggleDetached   = [this] { settings.rackDetached = ! settings.rackDetached; applyLayout(); };
    rack.onReloadPlugins    = [this] { reloadPlugins(); };
    statusBar.onClick       = [this] { diagnostic.setDismissable (console.status().isConnected()); diagnostic.setVisible (true); };
    djView.onOpenTiming     = [this] { openTiming(); };
    diagnostic.onOpenTiming = [this] { openTiming(); };
    statusBar.setMouseCursor (juce::MouseCursor::PointingHandCursor);

    for (auto* child : std::initializer_list<juce::Component*> { &sceneButton, &settingsButton, &mixerButton, &consoleButton, &studioButton, &djButton, &panicButton, &rackButton })
        toolbar.addAndMakeVisible (child);
    for (auto* child : std::initializer_list<juce::Component*> { &toolbar, &mixer, &surface, &statusBar })
        addAndMakeVisible (child);
    for (auto* child : std::initializer_list<juce::Component*> { &studioView, &djView, &sideMixer })
        addChildComponent (child);
    addChildComponent (rack);
    addChildComponent (diagnostic);
    setWantsKeyboardFocus (true);

    const bool small = settings.mode == MainMode::console;
    setSize (small ? 1010 : 1640, small ? 780 : 900);
    applyLayout();
}

MainView::~MainView()
{
    rackWindow.reset();
    settingsWindow.reset();
    timingWindow.reset();
    eqWindow.reset();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

void MainView::timerCallback()
{
    // Le studio et les platines avancent toujours, même cachés. Formes d'onde à 60 images par seconde,
    // console à 30 : interroger Voicemeeter plus souvent ne servirait à rien.
    studio.pump();
    dj.pump();
    if (settings.mode == MainMode::studio)
        studioView.refresh();
    else if (settings.mode == MainMode::dj)
        djView.refresh();
    skipConsole = hasSideMixer() && ! skipConsole;
    if (skipConsole)
        return;

    console.pump();
    if (hasSideMixer())
        sideMixer.refresh();
    else if (settings.mode == MainMode::console)
    {
        for (auto& s : surface.strips)
            s->refresh();
        surface.master->refresh();
    }
    else
        mixer.refresh();
    if (rack.isShowing())
        rack.refresh();
    statusBar.repaint();
    panicButton.setCurrent (console.isPanic());
    panicButton.setButtonText (console.isPanic() ? utf8 ("REMETTRE LE SON") : juce::String ("COUPER TOUT"));

    const auto title = utf8 (console.state().sceneName) + utf8 ("  ▾");
    if (sceneButton.getButtonText() != title)
        sceneButton.setButtonText (title);

    // Le moteur de routage est un prérequis : l'assistant couvre la console jusqu'à la connexion.
    const bool connected = console.status().isConnected();
    if (! connected && ! diagnostic.isVisible())
    {
        diagnostic.setDismissable (false);
        diagnostic.setVisible (true);
    }
    else if (connected && ! wasConnected)
        diagnostic.setVisible (false);
    wasConnected = connected;
}

void MainView::show (MainMode mode)
{
    settings.mode = mode;
    applyLayout();
    grabKeyboardFocus(); // les raccourcis de la nouvelle vue répondent tout de suite
}

void MainView::applyLayout()
{
    const auto mode = settings.mode;
    mixer.setVisible (mode == MainMode::mixer);
    surface.setVisible (mode == MainMode::console);
    studioView.setVisible (mode == MainMode::studio);
    djView.setVisible (mode == MainMode::dj);
    sideMixer.setVisible (hasSideMixer());
    panicButton.setVisible (! hasSideMixer()); // sinon, il est en haut du mélangeur latéral
    mixerButton.setToggleState (mode == MainMode::mixer, juce::dontSendNotification);
    consoleButton.setToggleState (mode == MainMode::console, juce::dontSendNotification);
    studioButton.setCurrent (mode == MainMode::studio);
    djButton.setCurrent (mode == MainMode::dj);
    startTimerHz (hasSideMixer() ? 60 : 30);
    rackButton.setToggleState (settings.rackShown, juce::dontSendNotification);

    rackWindow.reset();
    rack.setDetached (settings.rackDetached);
    rack.setVisible (settings.rackShown);
    if (settings.rackShown && settings.rackDetached)
        rackWindow = std::make_unique<RackWindow> (rack,
                                                   [safe = SafePointer (this)]
                                                   {
                                                       if (safe == nullptr)
                                                           return;
                                                       safe->settings.rackShown = false;
                                                       safe->applyLayout();
                                                   },
                                                   [this] (const juce::KeyPress& key) { return keyPressed (key); });
    else if (settings.rackShown)
    {
        addAndMakeVisible (rack);
        diagnostic.toFront (false);
    }
    resized();
    if (onSettingsChanged)
        onSettingsChanged();
}

void MainView::openRack (RackId id)
{
    if (! settings.rackShown)
    {
        settings.rackShown = true;
        applyLayout();
    }
    rack.show (id);
    raiseRackWindow();
}

void MainView::raiseRackWindow()
{
    if (rackWindow != nullptr)
        rackWindow->toFront();
}

void MainView::resized()
{
    // Barres agrandies comme le reste sur un très grand écran.
    auto area = getLocalBounds();
    const float barScale = std::max (1.0f, std::min ((float) getWidth() / (float) MixerView::kNominalWidth, (float) getHeight() / 900.0f));
    const auto placeBar = [barScale] (juce::Component& bar, juce::Rectangle<int> place)
    {
        bar.setTransform (juce::AffineTransform::scale (barScale).translated (place.getPosition()));
        bar.setBounds (0, 0, juce::roundToInt (std::ceil ((float) place.getWidth() / barScale)), juce::roundToInt ((float) place.getHeight() / barScale));
    };
    placeBar (toolbar, area.removeFromTop (juce::roundToInt (kToolbarHeight * barScale)));
    const auto statusArea = area.removeFromBottom (juce::roundToInt (kStatusHeight * barScale));
    placeBar (statusBar, statusArea);
    auto bar = toolbar.getLocalBounds().reduced (8, 6);
    // Dans une fenêtre étroite, les boutons se resserrent mais aucun ne disparaît, surtout pas l'urgence.
    const bool tight = bar.getWidth() < 1166;
    sceneButton.setBounds (bar.removeFromLeft (tight ? juce::jlimit (100, 220, bar.getWidth() - 613) : 220));
    bar.removeFromLeft (6);
    settingsButton.setBounds (bar.removeFromLeft (tight ? 92 : 110));
    rackButton.setBounds (bar.removeFromRight (tight ? 86 : 110));
    bar.removeFromRight (tight ? 4 : 12);
    djButton.setBounds (bar.removeFromRight (tight ? 92 : 124));
    bar.removeFromRight (3);
    studioButton.setBounds (bar.removeFromRight (tight ? 68 : 100));
    bar.removeFromRight (tight ? 4 : 12);
    consoleButton.setBounds (bar.removeFromRight (tight ? 92 : 116));
    mixerButton.setBounds (bar.removeFromRight (tight ? 62 : 84));
    panicButton.setBounds (bar.removeFromRight (tight ? 98 : 140).reduced (tight ? 2 : 10, 0));
    diagnostic.setBounds (getLocalBounds().withBottom (statusArea.getY()));

    const bool docked = settings.rackShown && ! settings.rackDetached;
    const auto fit = [&area] (int width, int height) { return std::min ((float) area.getWidth() / (float) width, (float) area.getHeight() / (float) height); };
    const auto dockRack = [&] (float scale)
    {
        const auto space = area.removeFromRight (juce::roundToInt ((float) kRackMinWidth * scale));
        rack.setTransform (juce::AffineTransform::scale (scale).translated (space.getPosition()));
        rack.setBounds (0, 0, kRackMinWidth, juce::roundToInt ((float) space.getHeight() / scale));
    };
    if (! docked)
        rack.setTransform ({});

    if (hasSideMixer())
    {
        // Le mélangeur d'abord : il a toujours sa place, la vue prend le reste.
        juce::Component& view = settings.mode == MainMode::studio ? (juce::Component&) studioView : djView;
        const int minWidth    = settings.mode == MainMode::studio ? StudioView::kMinWidth : DjView::kMinWidth;
        const int minHeight   = settings.mode == MainMode::studio ? StudioView::kMinHeight : DjView::kMinHeight;
        const int extra       = docked ? kRackMinWidth : 0;
        const float large     = fit (MixerView::kNominalWidth + extra, MixerView::kNominalHeight);
        const float scale     = std::max (0.3f, large > 1.0f ? large : std::min (1.0f, fit (minWidth + SideMixer::kMinWidth + extra, minHeight)));
        const auto place = [scale] (juce::Component& c, juce::Rectangle<int> space)
        {
            c.setTransform (juce::AffineTransform::scale (scale).translated (space.getPosition()));
            c.setBounds (0, 0, juce::roundToInt (std::ceil ((float) space.getWidth() / scale)), juce::roundToInt (std::ceil ((float) space.getHeight() / scale)));
        };
        const float room = (float) area.getWidth() / scale - (float) extra;
        const float side = juce::jlimit ((float) SideMixer::kMinWidth, (float) SideMixer::kFullWidth, std::min (room * kSideShare, room - (float) minWidth));
        place (sideMixer, area.removeFromRight (juce::roundToInt (side * scale)));
        if (docked)
            dockRack (scale);
        place (view, area);
        return;
    }

    if (settings.mode == MainMode::console)
    {
        // La console garde ses proportions, centrée dans la place disponible.
        if (docked)
            dockRack (std::max (1.0f, fit (surface.getWidth() + kRackMinWidth, surface.getHeight())));
        const float scale = fit (surface.getWidth(), surface.getHeight());
        const float x = ((float) area.getWidth() - (float) surface.getWidth() * scale) * 0.5f, y = ((float) area.getHeight() - (float) surface.getHeight() * scale) * 0.5f;
        if (scale > 0.0f)
            surface.setTransform (juce::AffineTransform::scale (scale).translated ((float) area.getX() + x, (float) area.getY() + y));
        return;
    }

    // Le mixeur, lui, se redessine : colonnes plus larges, listes d'effets et faders plus longs. Il
    // n'est agrandi que sur un très grand écran, et réduit que si la hauteur manque.
    const float large = fit (MixerView::kNominalWidth + (docked ? kRackMinWidth : 0), MixerView::kNominalHeight);
    const float scale = std::max (0.3f, large > 1.0f ? large : std::min (1.0f, (float) area.getHeight() / (float) MixerView::kMinHeight));
    if (docked)
        dockRack (std::max (1.0f, scale));
    mixer.setTransform (juce::AffineTransform::scale (scale).translated (area.getPosition()));
    mixer.setBounds (0, 0, juce::roundToInt (std::ceil ((float) area.getWidth() / scale)), juce::roundToInt (std::ceil ((float) area.getHeight() / scale)));
}

void MainView::paint (juce::Graphics& g) { g.fillAll (colour::chassis.darker (0.25f)); }

bool MainView::keyPressed (const juce::KeyPress& key)
{
    using juce::KeyPress;
    using juce::ModifierKeys;
    if (key.isKeyCode (KeyPress::F12Key)) // dans toutes les vues
    {
        console.setPanic (! console.isPanic());
        return true;
    }
    if (settings.mode == MainMode::studio && studioView.handleKey (key))
        return true;
    if (settings.mode == MainMode::dj && djView.handleKey (key))
        return true;
    if (key == KeyPress ('o', ModifierKeys::commandModifier, 0)) openScene();
    else if (key == KeyPress ('n', ModifierKeys::commandModifier, 0)) newScene();
    else if (key == KeyPress ('s', ModifierKeys::commandModifier, 0)) saveScene (false);
    else if (key == KeyPress ('s', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0)) saveScene (true);
    else return false;
    return true;
}

// --- Scènes ---------------------------------------------------------------------------------
void MainView::showSceneMenu()
{
    juce::PopupMenu menu;
    menu.addItem (utf8 ("Nouvelle scène"), [this] { newScene(); });
    menu.addItem ("Ouvrir...   Ctrl+O", [this] { openScene(); });
    menu.addSeparator();
    menu.addItem ("Enregistrer   Ctrl+S", [this] { saveScene (false); });
    menu.addItem ("Enregistrer sous...   Ctrl+Maj+S", [this] { saveScene (true); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (sceneButton));
}

void MainView::newScene()
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle (utf8 ("Nouvelle scène"))
                                      .withMessage (utf8 ("Remettre tous les réglages à zéro ? Les changements non enregistrés seront perdus."))
                                      .withButton (utf8 ("Remettre à zéro"), 1).withButton ("Annuler", 0),
                                  [safe = SafePointer (this)] (int result)
                                  {
                                      if (safe == nullptr || result != 1)
                                          return;
                                      safe->sceneFile = juce::File();
                                      safe->console.loadScene (ConsoleState::makeDefault());
                                  });
}

void MainView::openScene()
{
    chooser = std::make_unique<juce::FileChooser> (utf8 ("Ouvrir une scène"), sceneFile, "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
    {
        const auto file = c.getResult();
        if (file == juce::File())
            return;
        const auto loaded = scene::fromJson (file.loadFileAsString().toStdString());
        if (! loaded)
            return showMessage (utf8 ("Scène illisible"), file.getFileName() + "\n\n" + utf8 (loaded.error));
        sceneFile = file;
        console.loadScene (*loaded.state);
    });
}

void MainView::saveScene (bool chooseFile)
{
    if (! chooseFile && sceneFile != juce::File())
        return writeSceneTo (sceneFile);
    auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    if (! folder.isDirectory())
        folder = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    chooser = std::make_unique<juce::FileChooser> (utf8 ("Enregistrer la scène"), sceneFile != juce::File() ? sceneFile : folder.getChildFile (utf8 ("Scène.json")), "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& c)
                          {
                              if (c.getResult() != juce::File())
                                  writeSceneTo (c.getResult().withFileExtension ("json"));
                          });
}

void MainView::writeSceneTo (const juce::File& file)
{
    auto scene = console.captureScene();
    scene.sceneName = file.getFileNameWithoutExtension().toStdString();
    if (! file.replaceWithText (utf8 (scene::toJson (scene)), false, false, "\n"))
        return showMessage ("Enregistrement impossible", file.getFullPathName());
    console.edit ([&] (ConsoleState& s) { s.sceneName = scene.sceneName; });
    sceneFile = file;
}

// --- Réglages -------------------------------------------------------------------------------
void MainView::showSettingsMenu()
{
    juce::PopupMenu menu;
    menu.addItem (utf8 ("Périphériques et plugins..."), [this] { openSettings(); });
    menu.addItem (utf8 ("Retour de la voix et délais..."), [this] { openTiming(); });
    menu.addItem ("Correction du casque...", [this] { openEq (kUnassigned); });
    menu.addItem ("Recharger les plugins", [this] { reloadPlugins(); });
    menu.addSeparator();
    const bool pdc = console.state().latencyCompensation;
    menu.addItem ("Compensation de latence (PDC)", true, pdc, [this, pdc] { console.edit ([&] (ConsoleState& s) { s.latencyCompensation = ! pdc; }); });
    menu.addSeparator();
    menu.addItem ("Diagnostic du moteur audio...", [this] { statusBar.onClick(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (settingsButton));
}

void MainView::openSettings()
{
    if (settingsWindow == nullptr)
    {
        auto panel = std::make_unique<SettingsPanel> (console, host, settings);
        panel->onChange = [this] { if (onSettingsChanged) onSettingsChanged(); };
        settingsWindow = std::make_unique<ToolWindow> (utf8 ("Réglages — Console 1202"), [safe = SafePointer (this)] { if (safe != nullptr) safe->settingsWindow.reset(); });
        settingsWindow->setContentOwned (panel.release(), true);
        settingsWindow->centreWithSize (settingsWindow->getWidth(), settingsWindow->getHeight());
    }
    settingsWindow->setVisible (true);
    settingsWindow->toFront (true);
}

void MainView::openTiming()
{
    if (timingWindow == nullptr)
    {
        timingWindow = std::make_unique<ToolWindow> (utf8 ("Retour de la voix et délais — Console 1202"), [safe = SafePointer (this)] { if (safe != nullptr) safe->timingWindow.reset(); });
        timingWindow->setContentOwned (new LatencyPanel (console, [this]
                                       {
                                           settings.devices = console.backend().deviceAssignments(); // un choix enregistré garde son nouveau pilote
                                           if (onSettingsChanged)
                                               onSettingsChanged();
                                       }), true);
        timingWindow->centreWithSize (timingWindow->getWidth(), timingWindow->getHeight());
    }
    timingWindow->setVisible (true);
    timingWindow->toFront (true);
}

void MainView::openEq (int bus)
{
    if (eqWindow == nullptr)
    {
        eqWindow = std::make_unique<ToolWindow> (utf8 ("Correction du casque — Console 1202"), [safe = SafePointer (this)] { if (safe != nullptr) safe->eqWindow.reset(); });
        eqWindow->setContentOwned (new EqPanel (console, settings, headphones, [this] (int b, AppSettings::OutputEq eq) { setOutputEq (b, std::move (eq)); }), true);
        eqWindow->centreWithSize (eqWindow->getWidth(), eqWindow->getHeight());
    }
    if (bus == kUnassigned)
    {
        const int phones = console.state().master.monitorBus;
        bus = phones != kUnassigned && phones < kNumHardwareBuses ? phones : (int) A1;
    }
    static_cast<EqPanel*> (eqWindow->getContentComponent())->show (bus);
    eqWindow->setVisible (true);
    eqWindow->toFront (true);
}

void MainView::setOutputEq (int bus, AppSettings::OutputEq eq)
{
    console.setOutputEq (bus, eq.eq);
    settings.outputEq[(size_t) bus] = std::move (eq);
    if (onSettingsChanged)
        onSettingsChanged();
}

void MainView::reloadPlugins()
{
    host.setLoadingEnabled (true);
    console.loadScene (console.captureScene(), true);
}
} // namespace c1202::ui
