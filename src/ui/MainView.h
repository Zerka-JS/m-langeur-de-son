#pragma once

#include "ChannelStrip.h"
#include "DiagnosticPanel.h"
#include "MasterSection.h"
#include "RackView.h"
#include "SettingsPanel.h"

namespace c1202::ui
{
// Contenu de la fenêtre : barre d'outils, console, rack ancré, barre d'état, assistant.
//
//   Console fidèle : les commandes de la console d'origine, rien d'autre.
//   Rack étendu    : + matrice A1..B3, départs FX 2-4, colonne des bus et rack, ancré ou détaché.
class MainView final : public juce::Component, private juce::Timer
{
public:
    MainView (ConsoleController&, PluginHost&, PluginWindows&, AppSettings&);
    ~MainView() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;

    std::function<void()> onSettingsChanged;
    // Rouvre les plugins absents ou écartés, en gardant leur état.
    void reloadPlugins();
    void openRack (RackId);

private:
    struct ConsoleSurface final : juce::Component // dessinée à taille fixe, puis mise à l'échelle
    {
        static constexpr int kHeight = 720;
        std::vector<std::unique_ptr<ChannelStrip>> strips;
        std::unique_ptr<MasterSection> master;
        void setExtended (bool);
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
    void setExtended (bool);
    void setRackDetached (bool);
    void showSceneMenu();
    void showSettingsMenu();
    void openSettings();
    void newScene();
    void openScene();
    void saveScene (bool chooseFile);
    void writeSceneTo (const juce::File&);

    ConsoleController& console;
    PluginHost& host;
    AppSettings& settings;

    Theme theme;
    ConsoleSurface surface;
    RackView rack;
    StatusBar statusBar;
    DiagnosticPanel diagnostic;
    juce::TextButton sceneButton, settingsButton { utf8 ("Réglages  ▾") }, compactButton { utf8 ("Console fidèle") }, extendedButton { utf8 ("Rack étendu") };
    std::unique_ptr<RackWindow> rackWindow;
    std::unique_ptr<juce::DocumentWindow> settingsWindow;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tooltips { this, 600 };
    juce::File sceneFile;
    bool wasConnected = false;
};
} // namespace c1202::ui
