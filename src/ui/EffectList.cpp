#include "EffectList.h"

#include "EffectPicker.h"
#include "RackView.h"

namespace c1202::ui
{
namespace
{
constexpr int kRow = 22, kPostLabel = 13;
constexpr const char* kDragTag = "effet";
} // namespace

// --- Une ligne ------------------------------------------------------------------------------
class EffectList::Row final : public juce::Component, public juce::SettableTooltipClient
{
public:
    Row (EffectList& o, Entry e) : owner (o), entry (e)
    {
        setWantsKeyboardFocus (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void refresh (const ConsoleController::SlotView& view, const SlotState& state)
    {
        const auto newName = utf8 (view.name);
        const bool nowFaulty = ! view.problem.empty(), nowOn = ! state.bypass && ! nowFaulty;
        missing = view.effect == nullptr;
        juce::String tip = newName;
        if (nowFaulty)
            tip << "\n" << utf8 (view.problem);
        else
        {
            const auto rate = owner.console.engine().sampleRate();
            tip << "\nCPU " << juce::String (view.cpuLoad * 100.0f, 1) << " %";
            if (view.latencySamples > 0 && rate > 0)
                tip << utf8 ("  ·  latence ") << juce::String (1000.0 * view.latencySamples / rate, 1) << " ms";
        }
        setTooltip (tip);
        if (newName != name || nowFaulty != faulty || nowOn != on || state.parallel != parallel || state.wet != wet)
        {
            name     = newName;
            faulty   = nowFaulty;
            on       = nowOn;
            parallel = state.parallel;
            wet      = state.wet;
            setTitle ("Effet " + name + (on ? "" : utf8 (", contourné")));
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().reduced (0, 1).toFloat();
        if (parallel) // accolé au précédent
        {
            g.setColour (colour::ledBlue);
            g.fillRect (area.removeFromLeft (3.0f));
            area.removeFromLeft (3.0f);
        }
        const auto tint = faulty ? colour::ledRed.withMultipliedBrightness (0.45f) : on ? juce::Colour (0xff3d5a4a) : juce::Colour (0xff3a3e44);
        g.setColour (isMouseOver (true) ? tint.brighter (0.15f) : tint);
        g.fillRoundedRectangle (area, 3.0f);
        if (wet < 1.0f) // part d'effet, en filet au bas de la ligne
        {
            g.setColour (colour::accent);
            g.fillRect (area.withTop (area.getBottom() - 2.0f).withWidth (area.getWidth() * wet));
        }
        if (hasKeyboardFocus (false))
        {
            g.setColour (colour::accent);
            g.drawRoundedRectangle (area.reduced (0.5f), 3.0f, 1.2f);
        }
        const auto dot = area.removeFromLeft (16.0f).withSizeKeepingCentre (7.0f, 7.0f);
        g.setColour (faulty ? colour::ledRed : on ? colour::ledGreen : colour::groove);
        g.fillEllipse (dot);
        g.setColour (on || faulty ? colour::silkscreen : colour::dim);
        g.setFont (font (12.0f));
        g.drawFittedText (name, area.withTrimmedRight (3.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || e.getDistanceFromDragStart() < 6)
            return;
        auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this);
        const auto position = locate();
        if (container != nullptr && position && ! container->isDragAndDropActive())
            container->startDragging (juce::Array<juce::var> { kDragTag, (int) entry.rack.kind, entry.rack.index, (int) *position }, this);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            showMenu();
        else if (! e.mouseWasDraggedSinceMouseDown())
            e.x < 18 ? toggle() : open();
    }
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.isKeyCode (juce::KeyPress::returnKey)) open();
        else if (key.isKeyCode (juce::KeyPress::spaceKey)) toggle();
        else if (key.isKeyCode (juce::KeyPress::deleteKey)) remove();
        else return false;
        return true;
    }

private:
    // La chaîne a pu changer depuis le dernier affichage : on retrouve toujours l'effet par son identifiant.
    std::optional<size_t> locate() const
    {
        const auto views = owner.console.slots (entry.rack);
        for (size_t i = 0; i < views.size(); ++i)
            if (views[i].id == entry.id)
                return i;
        return std::nullopt;
    }
    const SlotState* state() const
    {
        const auto p = locate();
        return p ? &owner.console.rackState (entry.rack).slots[*p] : nullptr;
    }

    void toggle()
    {
        if (const auto p = locate())
            owner.console.setSlotBypass (entry.rack, *p, on); // sur un slot en défaut, réactiver vaut nouvel essai
    }
    void remove()
    {
        if (const auto p = locate())
            owner.console.removeSlot (entry.rack, *p);
    }
    void open()
    {
        const auto p = locate();
        if (! p)
            return;
        if (state()->kind == SlotState::Kind::builtInFx)
            return programMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withDeletionCheck (*this));
        const auto view = owner.console.slots (entry.rack)[*p];
        if (view.effect != nullptr)
            owner.windows.show (*view.effect, RackView::windowTitle (view.name, entry.rack));
        else
            showMenu();
    }

    juce::PopupMenu programMenu()
    {
        juce::PopupMenu menu;
        for (int i = 0; i < spec::kNumPrograms; ++i)
            menu.addItem (juce::String (i + 1) + "  " + spec::kProgramNames[(size_t) i], true, state()->program == i, [this, i]
            {
                if (const auto p = locate())
                    owner.console.setSlotProgram (entry.rack, *p, i, state()->parameter);
            });
        return menu;
    }

    void showMenu()
    {
        const auto p = locate();
        if (! p)
            return;
        const auto& s = *state();
        juce::PopupMenu menu;
        menu.addSectionHeader (name);
        if (missing)
            menu.addItem (utf8 ("Réessayer de charger les plugins"), [this] { if (owner.onReloadPlugins) owner.onReloadPlugins(); });
        else if (s.kind == SlotState::Kind::builtInFx)
            menu.addSubMenu ("Programme", programMenu());
        else
            menu.addItem ("Ouvrir l'interface", [this] { open(); });
        menu.addItem ("Actif", ! missing, on, [this] { toggle(); });

        juce::PopupMenu mix;
        for (const int percent : { 100, 75, 50, 35, 25, 10 })
            mix.addItem (juce::String (percent) + " %", true, juce::roundToInt (s.wet * 100.0f) == percent, [this, percent]
            {
                if (const auto at = locate())
                    owner.console.setSlotWet (entry.rack, *at, (float) percent / 100.0f);
            });
        menu.addSubMenu ("Dry / Wet", mix);
        menu.addItem (utf8 ("En parallèle avec le précédent"), *p > 0, s.parallel, [this, next = ! s.parallel]
        {
            if (const auto at = locate())
                owner.console.setSlotParallel (entry.rack, *at, next);
        });
        if (owner.postRack)
        {
            const bool isPost = entry.rack == *owner.postRack;
            menu.addItem (utf8 (isPost ? "Placer avant le fader" : "Placer après le fader"), [this, isPost]
            {
                if (const auto at = locate())
                    owner.console.transferSlot (entry.rack, *at, isPost ? owner.mainRack : *owner.postRack, SIZE_MAX);
            });
        }
        menu.addSeparator();
        menu.addItem (utf8 ("Réglages détaillés..."), [this] { if (owner.onOpenRack) owner.onOpenRack (entry.rack); });
        menu.addItem ("Retirer", [this] { remove(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withDeletionCheck (*this));
    }

    EffectList& owner;
    const Entry entry;
    juce::String name;
    bool on = false, faulty = false, parallel = false, missing = false;
    float wet = 1.0f;
};

// --- La liste -------------------------------------------------------------------------------
EffectList::EffectList (ConsoleController& c, PluginHost& h, PluginWindows& w, RackId main, std::optional<RackId> post)
    : console (c), host (h), windows (w), mainRack (main), postRack (post)
{
    addButton.setTooltip (RackView::describe (main) + utf8 (" : ajouter un effet"));
    addButton.setColour (juce::TextButton::buttonColourId, colour::section);
    addButton.setColour (juce::TextButton::textColourOffId, colour::accent.brighter (0.3f));
    addButton.onClick = [this] { add(); };
    postLabel.setText (utf8 ("après le fader"), juce::dontSendNotification);
    postLabel.setFont (font (9.5f));
    postLabel.setColour (juce::Label::textColourId, colour::dim);
    postLabel.setInterceptsMouseClicks (false, false);
    holder.addChildComponent (postLabel);
    holder.setInterceptsMouseClicks (false, true);
    viewport.setViewedComponent (&holder, false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (6);
    addAndMakeVisible (viewport);
    addAndMakeVisible (addButton);
}

EffectList::~EffectList() = default;

void EffectList::add()
{
    showEffectPicker (host, addButton, [safe = SafePointer (this)] (SlotState slot)
    {
        if (safe == nullptr)
            return;
        auto& self = *safe;
        self.console.addSlot (self.mainRack, std::move (slot));
        // Comme dans les stations audio : le plugin ajouté s'ouvre aussitôt.
        if (const auto added = self.console.slots (self.mainRack).back(); added.effect != nullptr)
            self.windows.show (*added.effect, RackView::windowTitle (added.name, self.mainRack));
        self.refresh();
        self.viewport.setViewPosition (0, self.holder.getHeight());
    });
}

void EffectList::refresh()
{
    std::vector<Entry> now;
    std::vector<std::pair<ConsoleController::SlotView, const SlotState*>> views;
    const auto collect = [&] (RackId rack)
    {
        const auto& states = console.rackState (rack).slots;
        auto slots = console.slots (rack);
        for (size_t i = 0; i < slots.size(); ++i)
        {
            now.push_back ({ rack, slots[i].id });
            views.emplace_back (std::move (slots[i]), &states[i]);
        }
    };
    collect (mainRack);
    if (postRack)
        collect (*postRack);
    if (now != shown)
    {
        rebuild (std::move (now));
        for (size_t i = 0; i < views.size(); ++i)
            if (views[i].first.effect != nullptr)
                windows.rename (*views[i].first.effect, RackView::windowTitle (views[i].first.name, shown[i].rack));
    }
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i]->refresh (views[i].first, *views[i].second);
}

void EffectList::rebuild (std::vector<Entry> entries)
{
    rows.clear();
    shown = std::move (entries);
    for (const auto& e : shown)
    {
        rows.push_back (std::make_unique<Row> (*this, e));
        holder.addAndMakeVisible (*rows.back());
    }
    layOutRows();
}

void EffectList::resized()
{
    layOutRows();
}

void EffectList::layOutRows()
{
    const bool hasPost = postRack && std::any_of (shown.begin(), shown.end(), [this] (const Entry& e) { return e.rack == *postRack; });
    const int height = (int) rows.size() * kRow + (hasPost ? kPostLabel : 0);
    // Le bouton suit le dernier effet ; quand la liste déborde, elle défile et lui reste en bas.
    auto area = getLocalBounds().reduced (3);
    viewport.setBounds (area.removeFromTop (std::min (height, area.getHeight() - kRow - 2)));
    addButton.setBounds (area.removeFromTop (kRow + 2).withTrimmedTop (2));
    addButton.setButtonText (addButton.getWidth() >= 96 ? "+ Ajouter un VST" : "+ VST");
    const int width = viewport.getWidth() - (height > viewport.getHeight() ? viewport.getScrollBarThickness() + 1 : 0);
    holder.setSize (width, height);
    postLabel.setVisible (hasPost);
    int y = 0;
    bool labelPlaced = false;
    for (size_t i = 0; i < rows.size(); ++i)
    {
        if (hasPost && ! labelPlaced && shown[i].rack == *postRack)
        {
            postLabel.setBounds (0, y, width, kPostLabel);
            y += kPostLabel;
            labelPlaced = true;
        }
        rows[i]->setBounds (0, y, width, kRow);
        y += kRow;
    }
}

void EffectList::paint (juce::Graphics& g)
{
    g.setColour (colour::groove);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
    if (dropLine)
    {
        g.setColour (colour::accent);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.75f), 4.0f, 1.5f);
        g.fillRect (3, viewport.getY() + *dropLine - viewport.getViewPositionY() - 1, getWidth() - 6, 3);
    }
}

// --- Glisser-déposer ------------------------------------------------------------------------
bool EffectList::isInterestedInDragSource (const SourceDetails& d)
{
    return d.description.isArray() && d.description.size() == 4 && d.description[0] == juce::var (kDragTag);
}

EffectList::Place EffectList::placeAt (juce::Point<int> point) const
{
    const int y = point.y - viewport.getY() + viewport.getViewPositionY();
    size_t position = 0;
    RackId rack = mainRack;
    int line = 0;
    for (size_t i = 0; i < rows.size(); ++i)
    {
        if (shown[i].rack != rack)
        {
            if (y < rows[i]->getY() - kPostLabel / 2) // au-dessus de la séparation : encore avant le fader
                break;
            rack     = shown[i].rack;
            position = 0;
            line     = rows[i]->getY();
        }
        if (y < rows[i]->getBounds().getCentreY())
            break;
        ++position;
        line = rows[i]->getBottom();
    }
    return { rack, position, line };
}

void EffectList::itemDragMove (const SourceDetails& d)
{
    dropLine = placeAt (d.localPosition).y;
    repaint();
}

void EffectList::itemDragExit (const SourceDetails&)
{
    dropLine.reset();
    repaint();
}

void EffectList::itemDropped (const SourceDetails& d)
{
    dropLine.reset();
    repaint();
    const RackId from { (RackId::Kind) (int) d.description[1], (int) d.description[2] };
    const auto position = (size_t) (int) d.description[3];
    auto to = placeAt (d.localPosition);
    if (juce::ModifierKeys::getCurrentModifiers().isCtrlDown())
        return console.copySlot (from, position, to.rack, to.position);
    if (from == to.rack && to.position > position)
        --to.position; // la place libérée décale la suite
    console.transferSlot (from, position, to.rack, to.position);
}
} // namespace c1202::ui
