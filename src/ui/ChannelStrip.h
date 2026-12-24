#pragma once

#include "BoundPanel.h"

namespace c1202::ui
{
// Une tranche. De haut en bas, l'ordre de la console : PAD et coupe-bas, GAIN, égaliseur, AUX, FX,
// PAN, PFL, fader. La vue étendue ajoute à droite les départs FX 2-4 et les boutons A1..B3.
class ChannelStrip final : public BoundPanel
{
public:
    static constexpr int kCompactWidth = 74, kExtendedWidth = 112;

    ChannelStrip (ConsoleController&, int channel);

    void setExtended (bool);
    void refresh() override;
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void (RackId)> onOpenRack;

private:
    struct Routes { size_t ch; template <typename S> auto& operator() (S& s) const { return s.channels[ch].routes; } };

    void showChannelMenu();
    void showInsertMenu();
    void rename();

    const int channel;
    const bool stereo;
    bool extended = false;
    juce::String fullName;

    juce::TextButton title;
    LedButton pad, lowCut, usb, pre, mute, solo, pfl;
    juce::TextButton inserts { "INS" };
    LabelledKnob gain, high, mid, low, aux, pan;
    std::array<std::unique_ptr<LabelledKnob>, kNumFxBuses> fx;
    Led peak;
    juce::uint32 peakSince = 0;
    Fader fader;
    LedMeter meter { 1 };
    RouteButtons<Routes> routes;
};
} // namespace c1202::ui
