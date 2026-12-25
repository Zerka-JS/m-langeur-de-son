#pragma once

#include "BoundPanel.h"

namespace c1202::ui
{
// Section de droite de la console fidèle : effets, départs et retours, USB, afficheur, écoute et
// fader L MIX R.
class MasterSection final : public BoundPanel
{
public:
    static constexpr int kWidth = 300;

    explicit MasterSection (ConsoleController&);

    void refresh() override;
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void (RackId)> onOpenRack;

private:
    // Sélecteur et PARAMETER agissent sur l'effet interne du bus FX 1, tant qu'il est présent.
    void editConsoleEffect (int program, float parameter);

    juce::SharedResourcePointer<Brand> brand;
    juce::Rectangle<int> fxBox, returnBox, usbBox, monitorBox;

    LedButton phantom;
    Led power { "POWER", colour::ledGreen }, signal { "SIGNAL", colour::ledGreen };
    LedButton fxOn, mainMute, usbMute;
    juce::Label programName;
    LabelledKnob program, parameter, auxSend, fxSend, fxToAux, fxToMix, phones, usbLevel;
    Fader mainFader;
    LedMeter mainMeter { 2 };
    juce::TextButton openFxRack { "RACK FX" }, openMasterRack { "INS MASTER" };
};
} // namespace c1202::ui
