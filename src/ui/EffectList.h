#pragma once

#include "Controls.h"
#include "control/ConsoleController.h"
#include "host/PluginHost.h"
#include "host/PluginWindows.h"

#include <optional>

namespace c1202::ui
{
// La zone d'effets d'une colonne du mixeur : la liste des VST, puis « + Ajouter un VST ».
//
//   clic            ouvrir le plugin (ou choisir le programme d'un effet interne)
//   clic sur le point   activer ou contourner
//   clic droit      dry/wet, avant ou après le fader, retirer...
//   glisser         changer d'ordre ou de colonne ; avec Ctrl, copier
class EffectList final : public juce::Component, public juce::DragAndDropTarget
{
public:
    // postFader : second rack, pour les voies qui ont un insert après le fader.
    EffectList (ConsoleController&, PluginHost&, PluginWindows&, RackId main, std::optional<RackId> postFader = {});
    ~EffectList() override;

    void refresh();
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void (RackId)> onOpenRack;
    std::function<void()> onReloadPlugins;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails& d) override { itemDragMove (d); }
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

private:
    class Row;
    struct Entry { RackId rack; std::uint64_t id; bool operator== (const Entry&) const = default; };
    struct Place { RackId rack; size_t position; int y; }; // où un effet déposé irait

    void add();
    void rebuild (std::vector<Entry>);
    void layOutRows();
    Place placeAt (juce::Point<int>) const;

    ConsoleController& console;
    PluginHost& host;
    PluginWindows& windows;
    const RackId mainRack;
    const std::optional<RackId> postRack;

    std::vector<Entry> shown;
    std::vector<std::unique_ptr<Row>> rows;
    juce::Component holder;
    juce::Label postLabel;
    juce::Viewport viewport;
    juce::TextButton addButton;
    std::optional<int> dropLine; // position du trait d'insertion
};
} // namespace c1202::ui
