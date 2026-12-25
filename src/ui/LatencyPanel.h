#pragma once

#include "BoundPanel.h"

namespace c1202::ui
{
juce::String formatMs (double ms);     // « 10.7 ms », « 511 ms »
juce::Colour delayColour (double ms);  // vert : on ne l'entend pas ; jaune ; rouge : gênant pour jouer

// Tout ce qui retarde le son et que le moteur audio laisse régler : délai de chaque sortie, taille des
// tampons. En haut, le retard qui en résulte ; en bas, la prochaine chose à essayer.
class LatencyPanel final : public juce::Component, private juce::Timer
{
public:
    explicit LatencyPanel (ConsoleController&);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override { refresh(); }
    void refresh();
    void fillBuffers (size_t driver, int current, double sampleRate);
    juce::String advice (const EngineTiming&, const ConsoleController::OutputDelay&) const;
    template <typename Change> void change (Change&& edit)
    {
        if (auto t = console.backend().timing())
        {
            edit (*t);
            console.backend().setTiming (*t);
            refresh();
        }
    }

    static constexpr std::array<int, 3> kPresets { 128, 256, 512 };

    ConsoleController& console;
    std::array<std::unique_ptr<SendBar>, kNumHardwareBuses> delays;
    std::array<juce::Label, kNumHardwareBuses> notes;
    juce::TextButton removeDelays { utf8 ("SUPPRIMER LES DÉLAIS") };
    std::array<juce::TextButton, kPresets.size()> presets;
    std::array<juce::ComboBox, kDriverNames.size()> buffers;
    std::array<juce::Label, kDriverNames.size()> driverLabels;
    juce::ToggleButton exclusive { utf8 ("Entrées WDM en mode exclusif : plus rapide, mais réservées à Voicemeeter") };
    juce::Label total, breakdown, hiddenDelays, hint;
    juce::Rectangle<int> delayTitle, bufferTitle;
    bool adjustable = false;
};
} // namespace c1202::ui
