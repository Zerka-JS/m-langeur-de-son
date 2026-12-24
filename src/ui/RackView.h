#pragma once

#include "BoundPanel.h"
#include "host/PluginHost.h"
#include "host/PluginWindows.h"

namespace c1202::ui
{
// Le rack modulaire : une chaîne à la fois, choisie dans la liste (inserts de voie, bus FX, master).
class RackView final : public BoundPanel
{
public:
    RackView (ConsoleController&, PluginHost&, PluginWindows&);
    ~RackView() override;

    void show (RackId);
    void refresh() override;
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void()> onToggleDetached, onReloadPlugins;
    void setDetached (bool);

    static juce::String describe (RackId);
    static juce::String windowTitle (const std::string& effect, RackId rack) { return juce::String::fromUTF8 (effect.c_str()) + juce::String::fromUTF8 (" — ") + describe (rack); }

private:
    class SlotRow;

    void chooseRack();
    void showAddMenu();
    void rebuildRows();

    PluginHost& host;
    PluginWindows& windows;
    RackId current { RackId::Kind::fx, 0 };
    std::vector<std::uint64_t> shownSlots;

    juce::TextButton rackChooser, detach, add { utf8 ("+  Ajouter un effet") };
    LedButton rackBypass, globalBypass, busOn;
    std::unique_ptr<LabelledKnob> send, toMix, toAux;
    juce::Label info, emptyHint;
    juce::Viewport viewport;
    juce::Component rowHolder;
    std::vector<std::unique_ptr<SlotRow>> rows;
};
} // namespace c1202::ui
