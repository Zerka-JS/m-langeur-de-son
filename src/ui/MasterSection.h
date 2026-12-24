#pragma once

#include "BoundPanel.h"

namespace c1202::ui
{
// Section de droite : effets, départs et retours, USB, afficheur, écoute et fader L MIX R.
// La vue étendue ajoute la colonne des huit bus.
class MasterSection final : public BoundPanel
{
public:
    static constexpr int kCompactWidth = 300, kBusColumnWidth = 158;

    explicit MasterSection (ConsoleController&);

    void setExtended (bool);
    void refresh() override;
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void (RackId)> onOpenRack;

private:
    struct FxRoutes { template <typename S> auto& operator() (S& s) const { return s.master.fxReturnRoutes; } };
    struct UsbRoutes { template <typename S> auto& operator() (S& s) const { return s.usbReturn.routes; } };

    // Sélecteur et PARAMETER agissent sur l'effet interne du bus FX 1, tant qu'il est présent.
    void editConsoleEffect (int program, float parameter);

    struct BusRow
    {
        juce::TextButton name;
        std::unique_ptr<Knob> gain;
        std::unique_ptr<LedButton> mute;
        LedMeter meter { 2 };
    };
    void showBusMenu (int bus);

    bool extended = false;
    juce::Rectangle<int> fxBox, returnBox, usbBox, monitorBox, busBox;

    LedButton phantom;
    Led power { "POWER", colour::ledGreen }, signal { "SIGNAL", colour::ledGreen };
    LedButton fxOn, mainMute, usbMute;
    juce::Label programName;
    LabelledKnob program, parameter, auxSend, fxSend, fxToAux, fxToMix, phones, usbLevel;
    Fader mainFader;
    LedMeter mainMeter { 2 };
    juce::TextButton openFxRack { "RACK FX" }, openMasterRack { "INS MASTER" };
    std::array<BusRow, kNumBuses> buses;
    RouteButtons<FxRoutes> fxRoutes;
    RouteButtons<UsbRoutes> usbRoutes;
};
} // namespace c1202::ui
