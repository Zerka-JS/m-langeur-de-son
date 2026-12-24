// Le mélangeur de la console, en étroit, toujours affiché à côté du studio et des platines : les mêmes
// voies, les mêmes faders, et de quoi tout couper d'un geste.
#pragma once

#include "BoundPanel.h"
#include "control/DjController.h"
#include "control/StudioController.h"

namespace c1202::ui
{
class SideMixer final : public juce::Component
{
public:
    static constexpr int kMinWidth = 210, kFullWidth = 512, kMinHeight = 420;

    SideMixer (ConsoleController&, StudioController&, DjController&);
    ~SideMixer() override;

    void refresh();
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    class Strip;
    class Master;

    ConsoleController& console;
    StudioController& studio;
    DjController& dj;
    std::vector<std::unique_ptr<Strip>> strips;
    std::unique_ptr<Master> master;
    juce::Component row;
    juce::Viewport viewport;
    LedButton panic, effectsOff;
    juce::TextButton stopPlayers;
};
} // namespace c1202::ui
