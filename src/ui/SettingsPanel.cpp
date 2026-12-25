#include "SettingsPanel.h"

#include "host/PluginFormats.h"

namespace c1202::ui
{
SettingsPanel::SettingsPanel (ConsoleController& c, PluginHost& h, AppSettings& s) : console (c), host (h), settings (s)
{
    for (auto& box : inputs)
        addAndMakeVisible (box);
    for (auto& box : outputs)
        addAndMakeVisible (box);
    for (auto* list : { &folderList, &blockedList })
    {
        list->setMultiLine (true);
        list->setReadOnly (true);
        list->setFont (font (12.0f));
        addAndMakeVisible (list);
    }
    for (auto* child : std::initializer_list<juce::Component*> { &deviceNote, &pluginStatus, &addFolderButton, &clearFolders, &scan, &unblock })
        addAndMakeVisible (child);
    deviceNote.setColour (juce::Label::textColourId, colour::dim);
    deviceNote.setFont (font (12.0f));
    pluginStatus.setFont (font (12.0f));

    addFolderButton.onClick = [this] { addFolder(); };
    clearFolders.onClick = [this]
    {
        settings.pluginFolders.clear();
        if (onChange)
            onChange();
    };
    scan.onClick = [this]
    {
        if (host.scanner().progress().running)
            return host.scanner().cancel();
        juce::StringArray folders;
        for (const auto& f : settings.pluginFolders)
            folders.add (utf8 (f));
        host.scanner().scan (folders);
    };
    unblock.onClick = [this]
    {
        host.catalog().unblockAll();
        scan.onClick();
    };

    setSize (720, 600);
    refreshDevices();
    timerCallback();
    startTimerHz (4);
}

void SettingsPanel::timerCallback()
{
    const auto now = console.backend().devices();
    if (shownLayout != console.status().layout || ! std::equal (now.begin(), now.end(), shownDevices.begin(), shownDevices.end(), [] (const auto& a, const auto& b) { return a.id == b.id; }))
        refreshDevices();
    refreshPlugins();
}

void SettingsPanel::refreshDevices()
{
    shownDevices = console.backend().devices();
    shownLayout  = console.status().layout;
    const bool editable = console.backend().capabilities().canAssignDevices;
    const auto assignments = console.backend().deviceAssignments();

    const auto fill = [&] (juce::ComboBox& box, bool isInput, size_t index, const std::string& currentId)
    {
        box.clear (juce::dontSendNotification);
        if (! (isInput ? shownLayout.strips[index] : shownLayout.buses[index])) // le choix reste enregistré pour un autre moteur
        {
            box.addItem ("Absente de " + utf8 (console.status().engineName), 1);
            box.setSelectedId (1, juce::dontSendNotification);
            box.setEnabled (false);
            return;
        }
        box.addItem (index == 0 ? "Automatique" : "Aucun", 1);
        box.setSelectedId (1, juce::dontSendNotification);
        std::vector<std::string> ids { {} };
        for (const auto& d : shownDevices)
            if (d.isInput == isInput)
            {
                ids.push_back (d.id);
                box.addItem (utf8 (d.name), (int) ids.size());
                if (d.id == currentId)
                    box.setSelectedId ((int) ids.size(), juce::dontSendNotification);
            }
        if (! currentId.empty() && box.getSelectedId() == 1) // choisi, mais débranché : on ne l'oublie pas
        {
            ids.push_back (currentId);
            box.addItem (utf8 (currentId) + utf8 (" (absent)"), (int) ids.size());
            box.setSelectedId ((int) ids.size(), juce::dontSendNotification);
        }
        box.setEnabled (editable);
        box.onChange = [this, &box, isInput, index, ids]
        {
            auto wanted = console.backend().deviceAssignments();
            (isInput ? wanted.inputs[index] : wanted.outputs[index]) = ids[(size_t) box.getSelectedId() - 1];
            console.backend().setDeviceAssignments (wanted);
            settings.devices = wanted;
            if (onChange)
                onChange();
        };
    };
    for (size_t i = 0; i < inputs.size(); ++i)
        fill (inputs[i], true, i, assignments.inputs[i]);
    for (size_t i = 0; i < outputs.size(); ++i)
        fill (outputs[i], false, i, assignments.outputs[i]);

    deviceNote.setText (editable ? utf8 ("Ces choix restent sur cette machine : ils ne sont pas enregistrés dans les scènes.")
                                 : utf8 ("Pas de choix possible pour l'instant : moteur audio non connecté, ou simulation."), juce::dontSendNotification);
}

void SettingsPanel::refreshPlugins()
{
    const auto progress = host.scanner().progress();
    scan.setButtonText (progress.running ? "Interrompre" : "Analyser les plugins");
    pluginStatus.setText (progress.running ? utf8 ("Analyse ") + juce::String (progress.done + 1) + " / " + juce::String (std::max (1, progress.total)) + " : " + progress.current
                                           : juce::String (host.catalog().plugins().size()) + utf8 (" plugin(s) disponible(s)")
                                                 + (kVst2Supported ? utf8 (" — VST2 et VST3") : utf8 (" — VST3 seul (compilé sans VST2)")),
                          juce::dontSendNotification);

    juce::StringArray folders { utf8 ("(dossiers standard du système)") };
    for (const auto& f : settings.pluginFolders)
        folders.add (utf8 (f));
    if (const auto text = folders.joinIntoString ("\n"); folderList.getText() != text)
        folderList.setText (text, false);

    juce::StringArray blocked;
    for (const auto& f : host.catalog().blocked())
        blocked.add (juce::File (f.path).getFileName() + " : " + f.problem);
    if (blocked.isEmpty())
        blocked.add ("(aucun)");
    if (const auto text = blocked.joinIntoString ("\n"); blockedList.getText() != text)
        blockedList.setText (text, false);
}

void SettingsPanel::addFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Dossier de plugins VST");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c)
    {
        const auto folder = c.getResult().getFullPathName().toStdString();
        if (folder.empty() || std::find (settings.pluginFolders.begin(), settings.pluginFolders.end(), folder) != settings.pluginFolders.end())
            return;
        settings.pluginFolders.push_back (folder);
        if (onChange)
            onChange();
    });
}

void SettingsPanel::resized()
{
    auto area = getLocalBounds().reduced (18, 12);
    area.removeFromTop (26);
    auto left = area.removeFromTop (150);
    auto right = left.removeFromRight (left.getWidth() / 2).withTrimmedLeft (10);
    left.removeFromRight (10);
    for (auto& box : inputs)
        box.setBounds (left.removeFromTop (30).withTrimmedLeft (70).reduced (0, 2));
    for (auto& box : outputs)
        box.setBounds (right.removeFromTop (30).withTrimmedLeft (44).reduced (0, 2));
    deviceNote.setBounds (area.removeFromTop (24));

    area.removeFromTop (34);
    auto row = area.removeFromTop (28);
    scan.setBounds (row.removeFromLeft (170));
    row.removeFromLeft (10);
    pluginStatus.setBounds (row);
    area.removeFromTop (26);
    auto buttons = area.removeFromBottom (0);
    auto folders = area.removeFromTop (area.getHeight() / 2 - 14);
    buttons = folders.removeFromBottom (28);
    folders.removeFromBottom (6);
    folderList.setBounds (folders);
    addFolderButton.setBounds (buttons.removeFromLeft (170));
    buttons.removeFromLeft (8);
    clearFolders.setBounds (buttons.removeFromLeft (170));
    area.removeFromTop (28);
    unblock.setBounds (area.removeFromBottom (28).removeFromLeft (230));
    area.removeFromBottom (6);
    blockedList.setBounds (area);
}

void SettingsPanel::paint (juce::Graphics& g)
{
    g.fillAll (colour::chassis);
    g.setColour (colour::silkscreen);
    g.setFont (font (15.0f, true));
    g.drawText (utf8 ("Entrées matérielles"), inputs[0].getBounds().translated (-70, -26).withWidth (260), juce::Justification::centredLeft);
    g.drawText (utf8 ("Sorties matérielles"), outputs[0].getBounds().translated (-44, -26).withWidth (260), juce::Justification::centredLeft);
    g.drawText ("Plugins", scan.getBounds().translated (0, -30).withWidth (260), juce::Justification::centredLeft);
    g.setFont (font (12.0f, true));
    g.setColour (colour::dim);
    g.drawText (utf8 ("Dossiers analysés"), folderList.getBounds().translated (0, -20).withHeight (18), juce::Justification::centredLeft);
    g.drawText (utf8 ("Fichiers bloqués ou inutilisables"), blockedList.getBounds().translated (0, -20).withHeight (18), juce::Justification::centredLeft);
    for (size_t i = 0; i < inputs.size(); ++i)
        g.drawText (utf8 ("Entrée ") + juce::String ((int) i + 1), inputs[i].getBounds().translated (-70, 0).withWidth (66), juce::Justification::centredLeft);
    for (size_t i = 0; i < outputs.size(); ++i)
        g.drawText (kBusNames[i], outputs[i].getBounds().translated (-44, 0).withWidth (40), juce::Justification::centredLeft);
}
} // namespace c1202::ui
