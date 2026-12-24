// Panneau dont les commandes sont liées à des champs de ConsoleState, dans les deux sens.
#pragma once

#include "Controls.h"
#include "control/ConsoleController.h"

#include <vector>

namespace c1202::ui
{
class BoundPanel : public juce::Component
{
public:
    explicit BoundPanel (ConsoleController& c) : console (c) {}

    // Appelé à chaque rafraîchissement : suit les changements venus de Voicemeeter ou d'une scène.
    virtual void refresh()
    {
        for (const auto& r : refreshers)
            r (console.state());
    }

protected:
    // `field` renvoie une référence au champ : [] (auto& s) -> auto& { return s.master.auxSendDb; }
    template <typename Control, typename Field> void bind (Control& control, Field field)
    {
        control.onEdit = [this, field] (auto value) { console.edit ([&] (ConsoleState& s) { field (s) = value; }); };
        refreshers.push_back ([&control, field] (const ConsoleState& s) { control.setCurrent (field (s)); });
        addAndMakeVisible (control);
    }
    template <typename Field> void bind (LabelledKnob& control, Field field)
    {
        bind (control.knob, field);
        control.addAndMakeVisible (control.knob);
        addAndMakeVisible (control);
    }
    // Strips et bus offerts par le moteur connecté : Voicemeeter Banana n'a pas tout.
    const RouterLayout& layout() const { return console.status().layout; }
    void follow (std::function<void (const ConsoleState&)> refresher) { refreshers.push_back (std::move (refresher)); }

    ConsoleController& console;

private:
    std::vector<std::function<void (const ConsoleState&)>> refreshers;
};

// Rangée de boutons A1..B3.
template <typename Field>
class RouteButtons final : public BoundPanel
{
public:
    RouteButtons (ConsoleController& c, const juce::String& source, Field mask, int columns) : BoundPanel (c), columnCount (columns)
    {
        for (size_t b = 0; b < (size_t) kNumBuses; ++b)
        {
            buttons[b] = std::make_unique<LedButton> (kBusNames[b], source + utf8 (" → bus ") + kBusNames[b], b < kNumHardwareBuses ? colour::ledGreen : colour::ledBlue);
            bind (*buttons[b], [mask, b] (auto& s) -> auto& { return mask (s)[b]; });
        }
    }
    void refresh() override
    {
        BoundPanel::refresh();
        for (size_t b = 0; b < buttons.size(); ++b)
            buttons[b]->setEnabled (layout().buses[b]);
    }
    void resized() override
    {
        const int rows = (kNumBuses + columnCount - 1) / columnCount, w = getWidth() / columnCount, h = getHeight() / rows;
        for (int b = 0; b < kNumBuses; ++b)
            buttons[(size_t) b]->setBounds (juce::Rectangle<int> (b % columnCount * w, b / columnCount * h, w, h).reduced (1));
    }

private:
    std::array<std::unique_ptr<LedButton>, kNumBuses> buttons;
    int columnCount;
};
} // namespace c1202::ui
