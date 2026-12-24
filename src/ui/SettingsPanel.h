#pragma once

#include "BoundPanel.h"
#include "control/AppSettings.h"
#include "host/PluginHost.h"

namespace c1202::ui
{
// Réglages propres à la machine : périphériques physiques et dossiers de plugins.
class SettingsPanel final : public juce::Component, private juce::Timer
{
public:
    SettingsPanel (ConsoleController&, PluginHost&, AppSettings&);
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void()> onChange; // réglages à enregistrer

private:
    void timerCallback() override;
    void refreshDevices();
    void refreshPlugins();
    void addFolder();

    ConsoleController& console;
    PluginHost& host;
    AppSettings& settings;

    std::vector<AudioDevice> shownDevices;
    RouterLayout shownLayout;
    std::array<juce::ComboBox, kNumHardwareStrips> inputs;
    std::array<juce::ComboBox, kNumHardwareBuses> outputs;
    juce::Label deviceNote, pluginStatus;
    juce::TextEditor folderList, blockedList;
    juce::TextButton addFolderButton { utf8 ("Ajouter un dossier...") }, clearFolders { utf8 ("Retirer mes dossiers") }, scan { "Analyser les plugins" }, unblock { utf8 ("Réessayer les plugins bloqués") };
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace c1202::ui
