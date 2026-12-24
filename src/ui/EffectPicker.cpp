#include "EffectPicker.h"

namespace c1202::ui
{
namespace
{
class Picker final : public juce::Component, private juce::ListBoxModel, private juce::KeyListener, private juce::Timer
{
public:
    Picker (PluginHost& h, std::function<void (SlotState)> f) : host (h), onPick (std::move (f))
    {
        search.setTextToShowWhenEmpty (utf8 ("Rechercher un effet..."), colour::dim);
        search.setFont (font (15.0f));
        search.setTitle ("Rechercher un effet");
        search.onTextChange = [this] { filter(); };
        search.onReturnKey  = [this] { pick (list.getSelectedRow()); };
        search.onEscapeKey  = [this] { dismiss(); };
        search.addKeyListener (this);
        list.setModel (this);
        list.setRowHeight (26);
        status.setFont (font (12.0f));
        status.setColour (juce::Label::textColourId, colour::dim);
        for (auto* child : std::initializer_list<juce::Component*> { &search, &list, &status })
            addAndMakeVisible (child);
        reload();
        setSize (320, 400);
        startTimer (500); // l'analyse peut encore découvrir des plugins
    }
    ~Picker() override { search.removeKeyListener (this); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (4);
        search.setBounds (area.removeFromTop (28));
        area.removeFromTop (6);
        status.setBounds (area.removeFromBottom (20));
        list.setBounds (area);
    }
    void parentHierarchyChanged() override
    {
        if (isShowing())
            search.grabKeyboardFocus();
    }

private:
    struct Item { juce::String name, detail; SlotState slot; };

    void reload()
    {
        items.clear();
        auto plugins = host.catalog().plugins();
        std::sort (plugins.begin(), plugins.end(), [] (const auto& a, const auto& b) { return a.name.compareNatural (b.name) < 0; });
        for (const auto& p : plugins)
            if (! p.isInstrument) // un instrument n'a pas sa place dans une chaîne d'effets
                items.push_back ({ p.name, p.manufacturerName + (p.pluginFormatName == "VST" ? "  VST2" : "  " + p.pluginFormatName), PluginHost::slotFor (p) });
        const auto pluginCount = items.size();
        for (int i = 0; i < spec::kNumPrograms; ++i)
        {
            SlotState s;
            s.program = i;
            items.push_back ({ spec::kProgramNames[(size_t) i], "Effet interne", s });
        }
        const auto progress = host.scanner().progress();
        status.setText (progress.running  ? utf8 ("Analyse des plugins en cours...")
                        : pluginCount > 0 ? juce::String (pluginCount) + (pluginCount == 1 ? " plugin" : " plugins") + utf8 (" · les dossiers se règlent dans Réglages")
                                          : utf8 ("Aucun VST3 trouvé : ajoutez vos dossiers dans Réglages"),
                        juce::dontSendNotification);
        filter();
    }

    void filter()
    {
        const auto words = juce::StringArray::fromTokens (search.getText(), " ", {});
        shown.clear();
        for (const auto& item : items)
            if (std::all_of (words.begin(), words.end(), [text = item.name + " " + item.detail] (const auto& w) { return text.containsIgnoreCase (w); }))
                shown.push_back (&item);
        list.updateContent();
        list.selectRow (shown.empty() ? -1 : 0);
        list.repaint();
    }

    void pick (int row)
    {
        if (! juce::isPositiveAndBelow (row, (int) shown.size()))
            return;
        const auto callback = onPick;
        const auto slot = shown[(size_t) row]->slot;
        dismiss();
        callback (slot);
    }
    void dismiss()
    {
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }

    void timerCallback() override
    {
        const bool running = host.scanner().progress().running;
        const auto count = host.catalog().plugins().size();
        if (std::exchange (wasRunning, running) != running || std::exchange (lastCount, count) != count)
            reload();
    }
    using juce::Component::keyPressed;
    bool keyPressed (const juce::KeyPress& key, juce::Component*) override // flèches : dans la liste
    {
        const int step = key.isKeyCode (juce::KeyPress::downKey) ? 1 : key.isKeyCode (juce::KeyPress::upKey) ? -1 : 0;
        if (step == 0 || shown.empty())
            return false;
        list.selectRow (std::clamp (list.getSelectedRow() + step, 0, (int) shown.size() - 1));
        return true;
    }

    int getNumRows() override { return (int) shown.size(); }
    juce::String getNameForRow (int row) override { return shown[(size_t) row]->name; }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override { pick (row); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) shown.size()))
            return;
        const auto& item = *shown[(size_t) row];
        if (selected)
            g.fillAll (colour::accent.withAlpha (0.35f));
        auto area = juce::Rectangle<int> (w, h).reduced (8, 0);
        g.setColour (colour::dim);
        g.setFont (font (11.5f));
        g.drawText (item.detail, area.removeFromRight (120), juce::Justification::centredRight, true);
        g.setColour (colour::silkscreen);
        g.setFont (font (14.0f));
        g.drawText (item.name, area, juce::Justification::centredLeft, true);
    }

    PluginHost& host;
    std::function<void (SlotState)> onPick;
    std::vector<Item> items;
    std::vector<const Item*> shown;
    juce::TextEditor search;
    juce::ListBox list;
    juce::Label status;
    bool wasRunning = false;
    size_t lastCount = 0;
};
} // namespace

void showEffectPicker (PluginHost& host, juce::Component& anchor, std::function<void (SlotState)> onPick)
{
    juce::CallOutBox::launchAsynchronously (std::make_unique<Picker> (host, std::move (onPick)), anchor.getScreenBounds(), nullptr);
}
} // namespace c1202::ui
