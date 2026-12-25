#pragma once

#include "BoundPanel.h"

namespace c1202::ui
{
juce::String formatMs (double ms);     // « 10.7 ms », « 511 ms »
juce::Colour delayColour (double ms);  // vert : on ne l'entend pas ; jaune ; rouge : gênant pour parler ou jouer

// Le temps que met votre voix à revenir dans le casque, et tout ce qui permet de le raccourcir : délai et pilote de
// chaque sortie, pilote de chaque micro, taille des tampons. En bas, la prochaine chose à essayer.
class LatencyPanel final : public juce::Component, private juce::Timer
{
public:
    LatencyPanel (ConsoleController&, std::function<void()> onDriverChanged);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    struct Device
    {
        juce::Label name, card;
        juce::ComboBox driver;
        bool shown = false;
    };
    struct Output : Device
    {
        std::unique_ptr<SendBar> delay;
        juce::Label total;
    };

    void timerCallback() override { refresh(); }
    void refresh();
    void fillDevice (Device&, const DevicePath&);
    void fillBuffers (size_t driver, int current, double sampleRate);
    int preferredHeight() const;
    juce::String advice (const EngineTiming&, const EngineDevices&, int slowest) const;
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
    const std::function<void()> onDriverChanged;
    juce::Label total, breakdown, hiddenDelays, hint;
    juce::TextButton minimise { "RETARD AU MINIMUM" }, removeDelays { utf8 ("SUPPRIMER LES DÉLAIS") };
    std::array<Output, kNumHardwareBuses> outputs;
    std::array<Device, kNumHardwareStrips> inputs;
    std::array<juce::TextButton, kPresets.size()> presets;
    std::array<juce::ComboBox, kDriverNames.size()> buffers;
    std::array<juce::Label, kDriverNames.size()> driverLabels;
    juce::ToggleButton swift { utf8 ("Micros WDM au plus court (mode « swift ») : à décocher si le micro craque") };
    juce::ToggleButton exclusive { utf8 ("Micros WDM en mode exclusif : aussi rapide, mais réservés à Voicemeeter") };
    juce::Rectangle<int> outputTitle, inputTitle, bufferTitle;
    bool adjustable = false;
};
} // namespace c1202::ui
