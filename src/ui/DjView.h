// Les platines : deux morceaux qui défilent, deux plateaux, leur table de mixage et l'explorateur.
#pragma once

#include "MediaUi.h"
#include "TrackBrowser.h"

namespace c1202::ui
{
class DjView final : public juce::Component, public juce::DragAndDropContainer
{
public:
    static constexpr int kMinWidth = 900, kMinHeight = 690;

    DjView (ConsoleController&, DjController&, const juce::File& recordings);
    ~DjView() override;

    void refresh(); // 60 fois par seconde
    bool handleKey (const juce::KeyPress&);
    void stopRecording();
    std::function<void()> onOpenTiming; // réglage des délais

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    class WaveStrip;
    class Overview;
    class Jog;
    class DeckPanel;
    class Table;

    void load (int deck, const juce::File&);
    void toggleRecording();

    ConsoleController& console;
    DjController& dj;
    const juce::File recordings;
    double zoom = 0.0055; // secondes par pixel, à vitesse d'origine
    std::array<std::unique_ptr<WaveStrip>, kNumDecks> waves;
    std::array<std::unique_ptr<DeckPanel>, kNumDecks> panels;
    std::unique_ptr<Table> table;
    TrackBrowser browser;
};
} // namespace c1202::ui
