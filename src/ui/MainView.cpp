#include "MainView.h"

#include "core/model/SceneSerializer.h"

namespace c1202::ui
{
namespace
{
constexpr int kToolbarHeight = 40, kStatusHeight = 26, kRackMinWidth = 380;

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
        const auto latency = console.engine().latency().total();
        figures << juce::String (s.sampleRate / 1000.0, 1) << " kHz  /  " << s.blockSize << utf8 ("  ·  effets ")
                << juce::String (1000.0 * latency / std::max (1.0, s.sampleRate), 1) << utf8 (" ms  ·  CPU ")
                << juce::String (console.engine().cpuLoad() * 100.0f, 1) << utf8 (" %  ·  décrochages ") << juce::String (s.xruns);
    }
    g.setFont (font (12.5f));
    g.setColour (colour::silkscreen);
    g.drawText (figures, area.removeFromRight (360), juce::Justification::centredRight);
    g.setColour (colour::dim);
    if (! s.licenseNotice.empty() && getWidth() > 1100)
        text << utf8 ("  ·  ") << utf8 (s.licenseNotice);
    g.drawText (text, area, juce::Justification::centredLeft, true);
}

// --- Vue principale -------------------------------------------------------------------------
MainView::MainView (ConsoleController& c, PluginHost& h, PluginWindows& w, AppSettings& s)
    : console (c), host (h), settings (s), mixer (c, h, w), rack (c, h, w), statusBar (c), diagnostic (c)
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

    sceneButton.onClick     = [this] { showSceneMenu(); };
    settingsButton.onClick  = [this] { showSettingsMenu(); };
    mixerButton.onClick     = [this] { settings.consoleView = false; applyLayout(); };
    consoleButton.onClick   = [this] { settings.consoleView = true; applyLayout(); };
    rackButton.setTooltip (utf8 ("Chaîne par chaîne : ordre, parallèle, dry/wet, CPU et latence"));
    rackButton.onClick      = [this] { settings.rackShown = ! settings.rackShown; applyLayout(); };
    rack.onToggleDetached   = [this] { settings.rackDetached = ! settings.rackDetached; applyLayout(); };
    rack.onReloadPlugins    = [this] { reloadPlugins(); };
    statusBar.onClick       = [this] { diagnostic.setDismissable (console.status().isConnected()); diagnostic.setVisible (true); };
    statusBar.setMouseCursor (juce::MouseCursor::PointingHandCursor);

    for (auto* child : std::initializer_list<juce::Component*> { &sceneButton, &settingsButton, &mixerButton, &consoleButton, &rackButton })
        toolbar.addAndMakeVisible (child);
    for (auto* child : std::initializer_list<juce::Component*> { &toolbar, &mixer, &surface, &statusBar })
        addAndMakeVisible (child);
    addChildComponent (rack);
    addChildComponent (diagnostic);
    setWantsKeyboardFocus (true);

    setSize (settings.consoleView ? 1010 : 1640, settings.consoleView ? 780 : 900);
    applyLayout();
    startTimerHz (30);
}

MainView::~MainView()
{
    rackWindow.reset();
    settingsWindow.reset();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

void MainView::timerCallback()
{
    console.pump();
    if (settings.consoleView)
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

void MainView::applyLayout()
{
    mixer.setVisible (! settings.consoleView);
    surface.setVisible (settings.consoleView);
    mixerButton.setToggleState (! settings.consoleView, juce::dontSendNotification);
    consoleButton.setToggleState (settings.consoleView, juce::dontSendNotification);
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
    sceneButton.setBounds (bar.removeFromLeft (220));
    bar.removeFromLeft (6);
    settingsButton.setBounds (bar.removeFromLeft (110));
    rackButton.setBounds (bar.removeFromRight (120));
    bar.removeFromRight (12);
    consoleButton.setBounds (bar.removeFromRight (120));
    mixerButton.setBounds (bar.removeFromRight (90));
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

    if (settings.consoleView)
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

void MainView::reloadPlugins()
{
    host.setLoadingEnabled (true);
    console.loadScene (console.captureScene(), true);
}
} // namespace c1202::ui
