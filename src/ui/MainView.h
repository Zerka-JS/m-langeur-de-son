#pragma once

#include "ChannelStrip.h"
#include "DiagnosticPanel.h"
#include "DjView.h"
#include "EqPanel.h"
#include "LatencyPanel.h"
#include "MasterSection.h"
#include "MixerView.h"
#include "RackView.h"
#include "SettingsPanel.h"
#include "SideMixer.h"
#include "StudioView.h"

namespace c1202::ui
{
// Contenu de la fenêtre : barre d'outils, mixeur ou console, rack détaillé, barre d'état, assistant.
//
//   Mixeur         : une colonne par voie, retour et bus d'effets, chacune avec ses VST.
//   Console fidèle : les commandes de la console d'origine, rien d'autre.
//   Studio         : pistes, clips, enregistrement et mixage.
//   Platines DJ    : deux platines, leur table et l'explorateur de morceaux.
//
// À côté du studio et des platines, le mélangeur reste toujours affiché : il n'y a pas de commande pour
// le fermer. Changer de vue n'arrête rien de ce qui joue.
//
//   Rack détaillé  : panneau en option, ancré à droite ou dans sa propre fenêtre.
class MainView final : public juce::Component, private juce::Timer
{
public:
    MainView (ConsoleController&, StudioController&, DjController&, PluginHost&, PluginWindows&, AppSettings&, HeadphoneLibrary&, const juce::File& djRecordings);
    ~MainView() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;

    std::function<void()> onSettingsChanged;
    // Rouvre les plugins absents ou écartés, en gardant leur état.
    void reloadPlugins();
    void openRack (RackId);
    void raiseRackWindow(); // le rack détaché passe devant la fenêtre principale

private:
    struct ConsoleSurface final : juce::Component // dessinée à taille fixe, puis mise à l'échelle
    {
        static constexpr int kHeight = 720;
        std::vector<std::unique_ptr<ChannelStrip>> strips;
        std::unique_ptr<MasterSection> master;
        void addAll();
        void resized() override;
        void paint (juce::Graphics&) override;
    };
    struct StatusBar final : juce::Component
    {
        explicit StatusBar (ConsoleController& c) : console (c) {}
        void paint (juce::Graphics&) override;
        void mouseUp (const juce::MouseEvent&) override { if (onClick) onClick(); }
        std::function<void()> onClick;
        ConsoleController& console;
    };
    class RackWindow;

    void timerCallback() override;
    void applyLayout(); // après un changement de vue ou de place du rack
    void show (MainMode);
    bool hasSideMixer() const { return settings.mode == MainMode::studio || settings.mode == MainMode::dj; }
    void showSceneMenu();
    void showSettingsMenu();
    void openSettings();
    void openTiming();
    void openEq (int bus); // kUnassigned : là où est le casque
    void setOutputEq (int bus, AppSettings::OutputEq);
    void newScene();
    void openScene();
    void saveScene (bool chooseFile);
    void writeSceneTo (const juce::File&);

    ConsoleController& console;
    StudioController& studio;
    DjController& dj;
    PluginHost& host;
    AppSettings& settings;
    HeadphoneLibrary& headphones;

    Theme theme;
    MixerView mixer;
    ConsoleSurface surface;
    StudioView studioView;
    DjView djView;
    SideMixer sideMixer;
    RackView rack;
    StatusBar statusBar;
    DiagnosticPanel diagnostic;
    juce::Component toolbar;
    juce::TextButton sceneButton, settingsButton { utf8 ("Réglages  ▾") }, mixerButton { "Mixeur" }, consoleButton { utf8 ("Console fidèle") }, rackButton { utf8 ("Rack détaillé") };
    LedButton studioButton, djButton, panicButton;
    std::unique_ptr<RackWindow> rackWindow;
    std::unique_ptr<juce::DocumentWindow> settingsWindow, timingWindow, eqWindow;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tooltips { this, 600 };
    juce::File sceneFile;
    bool wasConnected = false, skipConsole = false;
};
} // namespace c1202::ui
