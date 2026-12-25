#pragma once

#include "BoundPanel.h"
#include "control/AppSettings.h"
#include "control/HeadphoneLibrary.h"

namespace c1202::ui
{
// Correction du casque : on tape son modèle, sa courbe mesurée est ramenée vers un son neutre. Un profil par
// sortie A1..A5.
class EqPanel final : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    // Une correction a changé : à appliquer et à enregistrer.
    using Change = std::function<void (int bus, AppSettings::OutputEq)>;
    EqPanel (ConsoleController&, const AppSettings&, HeadphoneLibrary&, Change);

    void show (int bus);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    struct Curve final : juce::Component
    {
        void set (const EqSettings&);
        void paint (juce::Graphics&) override;
        EqSettings eq;
    };

    int getNumRows() override { return (int) found.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { use(); }
    void returnKeyPressed (int) override { use(); }
    void selectedRowsChanged (int) override { refresh(); }

    void timerCallback() override { refresh(); }
    void refresh();
    void search();
    void fill();
    void use();
    void import();
    void say (const juce::String&, bool warning = false);
    const AppSettings::OutputEq& current() const { return settings.outputEq[(size_t) bus]; }

    ConsoleController& console;
    const AppSettings& settings;
    HeadphoneLibrary& library;
    const Change change;

    int bus = 0;
    int target = 0; // la sortie pour laquelle un profil est en route
    bool searching = false; // la liste arrive : la recherche se fera à ce moment-là
    std::vector<Headphone> found;

    std::array<juce::TextButton, kNumHardwareBuses> outputs;
    juce::Label card, profile, info, credit;
    juce::ToggleButton enabled { utf8 ("Corriger la courbe de mon casque") };
    Curve curve;
    juce::TextEditor query;
    juce::TextButton searchButton { "RECHERCHER" }, useButton { "UTILISER CE PROFIL" }, importButton { "IMPORTER UN FICHIER..." }, removeButton { "RETIRER LE PROFIL" };
    juce::ListBox list { {}, this };
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace c1202::ui
