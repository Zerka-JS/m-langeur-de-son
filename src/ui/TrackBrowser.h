// Explorateur de morceaux des platines : dossiers, recherche dans les sous-dossiers, chargement d'un clic.
#pragma once

#include "MediaUi.h"
#include "control/DjController.h"

#include <mutex>
#include <thread>

namespace c1202::ui
{
class TrackBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    TrackBrowser (DjController&, const juce::File& recordings);

    void refresh();
    void openFolder (const juce::File&);
    std::function<void (int deck, const juce::File&)> onLoad;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    struct Entry { juce::File file; bool folder = false; };
    // Résultat d'un parcours, rempli par son thread et relevé par l'affichage.
    struct Scan
    {
        std::mutex mutex;
        std::vector<Entry> found;
        std::atomic<bool> finished { false };
    };

    void startScan();
    void open (int row);
    void chooseFolder();

    int getNumRows() override { return (int) entries.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { open (row); }
    void returnKeyPressed (int row) override { open (row); }
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;
    juce::String getTooltipForRow (int row) override;

    DjController& dj;
    const juce::File recordings;
    juce::File folder;
    std::vector<Entry> entries;
    std::shared_ptr<Scan> scan;
    std::jthread worker;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::TextButton music { "Musique" }, home { "Mes fichiers" }, sets { utf8 ("Sets enregistrés") }, other { "Autre dossier..." };
    IconButton up { IconButton::Icon::chevronUp, "Dossier parent" };
    juce::Label path;
    juce::TextEditor search;
    juce::ListBox list { {}, this };
    std::string shownDecks;
};
} // namespace c1202::ui
