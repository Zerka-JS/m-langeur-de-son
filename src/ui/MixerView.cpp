#include "MixerView.h"

namespace c1202::ui
{
namespace
{
constexpr int kMasterWidth = 116, kGroupGap = 8, kGap = 2;
} // namespace

MixerView::MixerView (ConsoleController& c, PluginHost& h, PluginWindows& w) : buses (c)
{
    for (int i = 0; i < spec::kNumChannels; ++i)
        columns.push_back (std::make_unique<ChannelColumn> (c, h, w, i));
    columns.push_back (std::make_unique<UsbColumn> (c, h, w));
    for (int i = 0; i < kNumFxBuses; ++i)
        columns.push_back (std::make_unique<FxColumn> (c, h, w, i));
    master = std::make_unique<MasterColumn> (c, h, w);

    const auto connect = [this] (MixerColumn& column)
    {
        column.effects.onOpenRack      = [this] (RackId id) { if (onOpenRack) onOpenRack (id); };
        column.effects.onReloadPlugins = [this] { if (onReloadPlugins) onReloadPlugins(); };
    };
    for (auto& column : columns)
    {
        connect (*column);
        strip.addAndMakeVisible (*column);
    }
    connect (*master);
    buses.onOpenTiming = [this] { if (onOpenTiming) onOpenTiming(); };
    buses.onToggleEq   = [this] (int bus) { if (onToggleEq) onToggleEq (bus); };
    buses.onOpenEq     = [this] (int bus) { if (onOpenEq) onOpenEq (bus); };
    viewport.setViewedComponent (&strip, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (10);
    addAndMakeVisible (viewport);
    addAndMakeVisible (*master);
    addAndMakeVisible (buses);
}

void MixerView::refresh()
{
    for (auto& column : columns)
        column->refresh();
    master->refresh();
    buses.refresh();
}

void MixerView::resized()
{
    const int count = (int) columns.size(), gaps = 2 * kGroupGap + (count - 3) * kGap;
    auto area = getLocalBounds();
    const bool scrolls = area.getWidth() - BusPanel::kWidth - kGap - kMasterWidth - kGroupGap < count * MixerColumn::kMinWidth + gaps;
    const auto scrollBar = area.removeFromBottom (scrolls ? viewport.getScrollBarThickness() : 0); // toutes les colonnes gardent la même hauteur
    const int height = area.getHeight();
    buses.setBounds (area.removeFromRight (BusPanel::kWidth));
    area.removeFromRight (kGap);
    master->setBounds (area.removeFromRight (kMasterWidth));
    area.removeFromRight (kGroupGap);
    viewport.setBounds (area.withBottom (area.getBottom() + scrollBar.getHeight()));

    const int width = juce::jlimit (MixerColumn::kMinWidth, MixerColumn::kMaxWidth, (area.getWidth() - gaps) / count);
    const int total = count * width + gaps;
    // Les derniers pixels sont répartis : la console va toujours d'un bord à l'autre.
    int spare = width < MixerColumn::kMaxWidth ? std::max (0, area.getWidth() - total) : 0;
    strip.setSize (total + spare, height);
    int x = 0;
    for (int i = 0; i < count; ++i)
    {
        const int w = width + (spare > 0 ? 1 : 0);
        spare -= spare > 0 ? 1 : 0;
        columns[(size_t) i]->setBounds (x, 0, w, height);
        x += w + (i == spec::kNumChannels - 1 || i == spec::kNumChannels ? kGroupGap : kGap);
    }
}

void MixerView::paint (juce::Graphics& g) { g.fillAll (colour::groove); }
} // namespace c1202::ui
