#pragma once

#include "MixerColumn.h"

namespace c1202::ui
{
// Le mixeur : 8 voies, le retour USB et les 4 bus d'effets côte à côte, puis le master et les bus,
// toujours visibles à droite. Les colonnes s'élargissent avec la fenêtre ; si elle est trop étroite,
// elles défilent.
class MixerView final : public juce::Component, public juce::DragAndDropContainer
{
public:
    static constexpr int kNominalWidth = 1500, kNominalHeight = 800, kMinHeight = 660;

    MixerView (ConsoleController&, PluginHost&, PluginWindows&);
    void refresh();
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void (RackId)> onOpenRack;
    std::function<void()> onReloadPlugins, onOpenTiming;
    std::function<void (int bus)> onToggleEq, onOpenEq; // correction du casque

private:
    std::vector<std::unique_ptr<MixerColumn>> columns; // celles qui défilent
    std::unique_ptr<MasterColumn> master;
    BusPanel buses;
    juce::Component strip;
    juce::Viewport viewport;
};
} // namespace c1202::ui
