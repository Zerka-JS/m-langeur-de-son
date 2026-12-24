#pragma once

#include "BoundPanel.h"

namespace c1202::ui
{
// Choix de l'entrée d'une voie et, si elle est mono, de son canal ; de l'entrée du retour USB.
// Partagés avec le mixeur.
juce::PopupMenu channelInputMenu (ConsoleController&, int channel);
juce::PopupMenu usbInputMenu (ConsoleController&);

// Une tranche de la console fidèle. De haut en bas, l'ordre de l'original : PAD et coupe-bas, GAIN,
// égaliseur, AUX, FX, PAN, PFL, fader.
class ChannelStrip final : public BoundPanel
{
public:
    static constexpr int kWidth = 74;

    ChannelStrip (ConsoleController&, int channel);

    void refresh() override;
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void (RackId)> onOpenRack;

private:
    void showChannelMenu();
    void showInsertMenu();
    void rename();

    const int channel;
    const bool stereo;

    juce::TextButton title;
    LedButton pad, lowCut, usb, pre, mute, solo, pfl;
    juce::TextButton inserts { "INS" };
    LabelledKnob gain, high, mid, low, aux, fx, pan;
    Led peak;
    juce::uint32 peakSince = 0;
    Fader fader;
    LedMeter meter { 1 };
};
} // namespace c1202::ui
