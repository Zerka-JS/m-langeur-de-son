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
void MainView::ConsoleSurface::setExtended (bool extended)
{
    int width = 0;
    for (auto& s : strips)
    {
        s->setExtended (extended);
        width += extended ? ChannelStrip::kExtendedWidth : ChannelStrip::kCompactWidth;
    }
    master->setExtended (extended);
    setSize (width + MasterSection::kCompactWidth + (extended ? MasterSection::kBusColumnWidth : 0), kHeight);
    resized();
}

void MainView::ConsoleSurface::resized()
{
    auto area = getLocalBounds();
    for (auto& s : strips)
        s->setBounds (area.removeFromLeft ((getWidth() - MasterSection::kCompactWidth) / (int) strips.size() > ChannelStrip::kExtendedWidth
                                               ? ChannelStrip::kExtendedWidth : ChannelStrip::kCompactWidth));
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
    : console (c), host (h), settings (s), rack (c, h, w), statusBar (c), diagnostic (c)
{
    // Toutes les fenêtres (plugins exclus) partagent le même style.
    juce::LookAndFeel::setDefaultLookAndFeel (&theme);

    for (int i = 0; i < spec::kNumChannels; ++i)
    {
        surface.strips.push_back (std::make_unique<ChannelStrip> (console, i));
        surface.strips.back()->onOpenRack = [this] (RackId id) { openRack (id); };
        surface.addAndMakeVisible (*surface.strips.back());
    }
    surface.master = std::make_unique<MasterSection> (console);
    surface.master->onOpenRack = [this] (RackId id) { openRack (id); };
    surface.addAndMakeVisible (*surface.master);

    sceneButton.onClick     = [this] { showSceneMenu(); };
    settingsButton.onClick  = [this] { showSettingsMenu(); };
    compactButton.onClick   = [this] { setExtended (false); };
    extendedButton.onClick  = [this] { setExtended (true); };
    rack.onToggleDetached   = [this] { setRackDetached (! settings.rackDetached); };
    rack.onReloadPlugins    = [this] { reloadPlugins(); };
    statusBar.onClick       = [this] { diagnostic.setDismissable (console.status().isConnected()); diagnostic.setVisible (true); };
    statusBar.setMouseCursor (juce::MouseCursor::PointingHandCursor);

    for (auto* child : std::initializer_list<juce::Component*> { &surface, &sceneButton, &settingsButton, &compactButton, &extendedButton, &statusBar })
        addAndMakeVisible (child);
    addChildComponent (rack);
    addChildComponent (diagnostic);
    setWantsKeyboardFocus (true);

    surface.setExtended (settings.extendedView);
    setSize (settings.extendedView ? 1640 : 1010, 780);
    setExtended (settings.extendedView);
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
    for (auto& s : surface.strips)
        s->refresh();
    surface.master->refresh();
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

void MainView::setExtended (bool extended)
{
    settings.extendedView = extended;
    compactButton.setToggleState (! extended, juce::dontSendNotification);
    extendedButton.setToggleState (extended, juce::dontSendNotification);
    surface.setExtended (extended);
    setRackDetached (settings.rackDetached);
}

void MainView::setRackDetached (bool detached)
{
    settings.rackDetached = detached;
    rackWindow.reset();
    rack.setDetached (detached);
    if (! settings.extendedView)
        rack.setVisible (false);
    else if (detached)
    {
        rack.setVisible (true);
        rackWindow = std::make_unique<RackWindow> (rack, [safe = SafePointer (this)] { if (safe != nullptr) safe->setRackDetached (false); },
                                                   [this] (const juce::KeyPress& key) { return keyPressed (key); });
    }
    else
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
    if (! settings.extendedView)
        setExtended (true);
    rack.show (id);
    if (rackWindow != nullptr)
        rackWindow->toFront();
}

void MainView::resized()
{
    auto area = getLocalBounds();
    auto bar = area.removeFromTop (kToolbarHeight).reduced (8, 6);
    sceneButton.setBounds (bar.removeFromLeft (220));
    bar.removeFromLeft (6);
    settingsButton.setBounds (bar.removeFromLeft (110));
    extendedButton.setBounds (bar.removeFromRight (120));
    compactButton.setBounds (bar.removeFromRight (120));
    statusBar.setBounds (area.removeFromBottom (kStatusHeight));
    diagnostic.setBounds (getLocalBounds().withTrimmedBottom (kStatusHeight));

    // La console garde ses proportions ; le rack ancré prend ce qui reste.
    const bool docked = settings.extendedView && rackWindow == nullptr;
    const auto fit = [&] (int rackWidth, int width) { return std::min ((float) area.getHeight() / (float) surface.getHeight(), (float) (area.getWidth() - rackWidth) / (float) width); };
    float scale = docked ? fit (0, surface.getWidth() + kRackMinWidth) : fit (0, surface.getWidth());
    if (docked && scale < 1.0f) // petit écran : le rack reste lisible, seule la console rétrécit
        scale = fit (kRackMinWidth, surface.getWidth());
    if (scale <= 0.0f)
        return;
    const float width = (float) surface.getWidth() * scale, height = (float) surface.getHeight() * scale;
    const float x = docked ? 0.0f : ((float) area.getWidth() - width) * 0.5f;
    surface.setTransform (juce::AffineTransform::scale (scale).translated ((float) area.getX() + x, (float) area.getY() + ((float) area.getHeight() - height) * 0.5f));
    if (docked)
    {
        // Grand écran : le rack grandit avec la console.
        const float rackScale = std::max (1.0f, scale);
        const auto space = area.withTrimmedLeft (juce::roundToInt (width));
        rack.setTransform (juce::AffineTransform::scale (rackScale).translated (space.getPosition()));
        rack.setBounds (0, 0, juce::roundToInt ((float) space.getWidth() / rackScale), juce::roundToInt ((float) space.getHeight() / rackScale));
    }
    else
        rack.setTransform ({});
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
