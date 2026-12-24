#include "RackView.h"

namespace c1202::ui
{
namespace
{
constexpr int kRowHeight = 78;

juce::String percentText (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + " %"; }

void setUpBar (juce::Slider& s, const juce::String& name, juce::Colour tint)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    s.setRange (0.0, 1.0);
    s.setPopupDisplayEnabled (true, true, nullptr);
    s.textFromValueFunction = [name] (double v) { return name + " : " + percentText ((float) v); };
    s.setTooltip (name);
    s.setTitle (name);
    s.setColour (juce::Slider::trackColourId, tint);
}
} // namespace

// --- Un slot --------------------------------------------------------------------------------
class RackView::SlotRow final : public juce::Component
{
public:
    SlotRow (RackView& o, size_t p) : owner (o), position (p),
        on ("ON", "En service, ou bypass", colour::ledGreen),
        parallel ("//", utf8 ("En parallèle avec le slot précédent"), colour::ledBlue)
    {
        const auto& state = slotState();
        isBuiltIn = state.kind == SlotState::Kind::builtInFx;

        on.onEdit       = [this] (bool active) { console().setSlotBypass (rack(), position, ! active); };
        parallel.onEdit = [this] (bool p2) { console().setSlotParallel (rack(), position, p2); };
        parallel.setEnabled (position > 0);
        setUpBar (wet, "Dry / Wet", colour::accent);
        wet.setDoubleClickReturnValue (true, 1.0);
        wet.onValueChange = [this] { console().setSlotWet (rack(), position, (float) wet.getValue()); };
        setUpBar (parameter, "PARAMETER", colour::knobFx);
        parameter.setDoubleClickReturnValue (true, 0.5);
        parameter.onValueChange = [this] { console().setSlotProgram (rack(), position, slotState().program, (float) parameter.getValue()); };

        name.setTooltip (isBuiltIn ? utf8 ("Choisir le programme") : utf8 ("Ouvrir l'interface du plugin"));
        name.onClick = [this] { openOrChoose(); };
        up.setTooltip (utf8 ("Monter dans la chaîne"));
        down.setTooltip (utf8 ("Descendre dans la chaîne"));
        up.onClick     = [this] { console().moveSlot (rack(), position, position - 1); };
        down.onClick   = [this] { console().moveSlot (rack(), position, position + 1); };
        remove.setTooltip ("Retirer du rack");
        remove.onClick = [this] { console().removeSlot (rack(), position); };
        retry.onClick  = [this] { if (owner.onReloadPlugins) owner.onReloadPlugins(); };

        for (auto* child : std::initializer_list<juce::Component*> { &on, &name, &parallel, &up, &down, &remove, &wet })
            addAndMakeVisible (child);
        addChildComponent (parameter);
        addChildComponent (retry);
        parameter.setVisible (isBuiltIn);
    }

    void refresh (const ConsoleController::SlotView& view, size_t count)
    {
        const auto& state = slotState();
        const bool faulty = ! view.problem.empty();
        on.setCurrent (! state.bypass && ! faulty);
        on.setEnabled (view.effect != nullptr);
        parallel.setCurrent (state.parallel);
        up.setEnabled (position > 0);
        down.setEnabled (position + 1 < count);
        if (! wet.isMouseButtonDown())
            wet.setValue (state.wet, juce::dontSendNotification);
        if (! parameter.isMouseButtonDown())
            parameter.setValue (state.parameter, juce::dontSendNotification);
        if (const auto text = utf8 (view.name); name.getButtonText() != text)
            name.setButtonText (text);

        const auto rate = console().engine().sampleRate();
        const auto latency = view.latencySamples > 0 && rate > 0 ? utf8 ("  ·  latence ") + juce::String (1000.0 * view.latencySamples / rate, 1) + " ms" : juce::String();
        const auto newInfo = faulty ? utf8 (view.problem) : "CPU " + juce::String (view.cpuLoad * 100.0f, 1) + " %" + latency;
        const bool newMissing = view.effect == nullptr;
        if (newInfo != info || faulty != isFaulty || newMissing != missing)
        {
            info     = newInfo;
            isFaulty = faulty;
            missing  = newMissing;
            retry.setVisible (missing);
            wet.setVisible (! faulty);
            parameter.setVisible (isBuiltIn && ! faulty);
            repaint();
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (8, 7);
        area.removeFromLeft (indent());
        auto top = area.removeFromTop (26);
        on.setBounds (top.removeFromLeft (36));
        top.removeFromLeft (6);
        remove.setBounds (top.removeFromRight (24));
        down.setBounds (top.removeFromRight (24));
        up.setBounds (top.removeFromRight (24));
        top.removeFromRight (6);
        parallel.setBounds (top.removeFromRight (30));
        top.removeFromRight (6);
        name.setBounds (top);
        area.removeFromTop (4);
        auto bars = area.removeFromTop (18);
        bars.removeFromLeft (34);
        if (isBuiltIn)
        {
            wet.setBounds (bars.removeFromLeft (bars.getWidth() / 2 - 30));
            bars.removeFromLeft (52);
            parameter.setBounds (bars);
        }
        else
            wet.setBounds (bars);
        textArea = area;
        retry.setBounds (getLocalBounds().reduced (8, 7).removeFromBottom (20).removeFromRight (80));
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().reduced (2, 2).toFloat();
        area.removeFromLeft ((float) indent());
        g.setColour (isFaulty ? colour::ledRed.withAlpha (0.16f) : colour::strip);
        g.fillRoundedRectangle (area, 5.0f);
        g.setColour (isFaulty ? colour::ledRed : colour::line);
        g.drawRoundedRectangle (area.reduced (0.5f), 5.0f, 1.0f);
        for (const float y : { area.getY() + 7.0f, area.getBottom() - 7.0f }) // vis de rack
            for (const float x : { area.getX() + 4.5f, area.getRight() - 4.5f })
                g.fillEllipse (juce::Rectangle<float> (3.0f, 3.0f).withCentre ({ x, y }));
        if (indent() > 0) // branche parallèle : accolée au slot précédent
        {
            g.setColour (colour::ledBlue);
            g.drawLine (12.0f, -4.0f, 12.0f, area.getCentreY(), 2.0f);
            g.drawLine (12.0f, area.getCentreY(), area.getX(), area.getCentreY(), 2.0f);
        }

        g.setFont (font (10.0f, true));
        g.setColour (colour::dim);
        if (! isFaulty)
        {
            g.drawText ("WET", wet.getBounds().withX (wet.getX() - 34).withWidth (32), juce::Justification::centredLeft);
            if (isBuiltIn)
                g.drawText ("PARAM", parameter.getBounds().withX (parameter.getX() - 46).withWidth (44), juce::Justification::centredRight);
        }
        g.setFont (font (11.0f));
        g.setColour (isFaulty ? colour::silkscreen : colour::dim);
        const auto box = isFaulty ? textArea.withTop (on.getBottom() + 3).withTrimmedRight (retry.isVisible() ? 90 : 0) : textArea;
        g.drawFittedText (info, box, juce::Justification::centredLeft, 2);
    }

private:
    ConsoleController& console() const { return owner.console; }
    RackId rack() const { return owner.current; }
    const SlotState& slotState() const { return console().rackState (rack()).slots.at (position); }
    int indent() const { return position > 0 && position < console().rackState (rack()).slots.size() && slotState().parallel ? 22 : 0; }

    void openOrChoose()
    {
        if (! isBuiltIn)
        {
            const auto views = console().slots (rack());
            if (position < views.size() && views[position].effect != nullptr)
                owner.windows.show (*views[position].effect, utf8 (views[position].name) + utf8 (" — ") + describe (rack()));
            return;
        }
        juce::PopupMenu menu;
        for (int p = 0; p < spec::kNumPrograms; ++p)
            menu.addItem (juce::String (p + 1) + "  " + spec::kProgramNames[(size_t) p], true, slotState().program == p,
                          [this, p] { console().setSlotProgram (rack(), position, p, slotState().parameter); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (name).withDeletionCheck (*this));
    }

    RackView& owner;
    const size_t position;
    bool isBuiltIn = false, isFaulty = false, missing = false;
    juce::String info;
    juce::Rectangle<int> textArea;
    LedButton on, parallel;
    juce::TextButton name, up { utf8 ("▲") }, down { utf8 ("▼") }, remove { utf8 ("✕") }, retry { utf8 ("Réessayer") };
    juce::Slider wet, parameter;
};

// --- Le rack --------------------------------------------------------------------------------
RackView::RackView (ConsoleController& c, PluginHost& h, PluginWindows& w)
    : BoundPanel (c), host (h), windows (w),
      rackBypass ("BYPASS", utf8 ("Contourner cette chaîne"), colour::ledRed),
      globalBypass ("BYPASS GLOBAL", utf8 ("Contourner tous les racks"), colour::ledRed),
      busOn ("ON", utf8 ("Bus d'effets en service"), colour::ledGreen)
{
    rackChooser.setTooltip (utf8 ("Choisir la chaîne à afficher"));
    rackChooser.onClick = [this] { chooseRack(); };
    detach.onClick      = [this] { if (onToggleDetached) onToggleDetached(); };
    add.onClick         = [this] { showAddMenu(); };
    rackBypass.onEdit   = [this] (bool b) { console.setRackBypass (current, b); };
    bind (globalBypass, [] (auto& s) -> auto& { return s.rackBypass; });
    for (auto* child : std::initializer_list<juce::Component*> { &rackChooser, &detach, &add, &rackBypass, &info, &viewport, &emptyHint })
        addAndMakeVisible (child);
    addChildComponent (busOn);
    busOn.onEdit = [this] (bool on) { console.edit ([&] (ConsoleState& s) { s.fx[(size_t) current.index].on = on; }); };

    info.setFont (font (12.0f));
    info.setColour (juce::Label::textColourId, colour::dim);
    emptyHint.setJustificationType (juce::Justification::centred);
    emptyHint.setColour (juce::Label::textColourId, colour::dim);
    emptyHint.setText (utf8 ("Chaîne vide : le signal passe sans être modifié."), juce::dontSendNotification);
    viewport.setViewedComponent (&rowHolder, false);
    viewport.setScrollBarsShown (true, false);
    setDetached (false);
    show (current);
}

RackView::~RackView() = default;

juce::String RackView::describe (RackId id)
{
    switch (id.kind)
    {
        case RackId::Kind::channelPre:  return "Voie " + juce::String (spec::kChannelNames[(size_t) id.index]) + utf8 (" · pré-fader");
        case RackId::Kind::channelPost: return "Voie " + juce::String (spec::kChannelNames[(size_t) id.index]) + utf8 (" · post-fader");
        case RackId::Kind::fx:          return "Bus FX " + juce::String (id.index + 1);
        case RackId::Kind::master:      break;
    }
    return "Master";
}

void RackView::setDetached (bool detached)
{
    detach.setButtonText (detached ? "Ancrer" : utf8 ("Détacher"));
    detach.setTooltip (detached ? utf8 ("Remettre le rack dans la fenêtre principale") : utf8 ("Ouvrir le rack dans sa propre fenêtre"));
}

void RackView::show (RackId id)
{
    current = id;
    rackChooser.setButtonText (describe (id) + utf8 ("  ▾"));

    const bool isFx = id.kind == RackId::Kind::fx;
    busOn.setVisible (isFx);
    const auto makeKnob = [&] (std::unique_ptr<LabelledKnob>& knob, const char* label, float initial, float FxBusState::* field)
    {
        knob.reset();
        if (! isFx)
            return;
        knob = std::make_unique<LabelledKnob> (label, describe (id) + " " + label, ValueControl::send (initial), colour::knobFx);
        knob->knob.onEdit = [this, field] (float v) { console.edit ([&] (ConsoleState& s) { s.fx[(size_t) current.index].*field = v; }); };
        addAndMakeVisible (*knob);
    };
    makeKnob (send, "SEND", 0.0f, &FxBusState::sendDb);
    makeKnob (toMix, "TO MIX", 0.0f, &FxBusState::returnToMixDb);
    makeKnob (toAux, "TO AUX", kOffDb, &FxBusState::returnToAuxDb);

    rebuildRows();
    resized();
    refresh();
}

void RackView::rebuildRows()
{
    rows.clear();
    shownSlots.clear();
    for (const auto& s : console.slots (current))
    {
        rows.push_back (std::make_unique<SlotRow> (*this, rows.size()));
        shownSlots.push_back (s.id);
        rowHolder.addAndMakeVisible (*rows.back());
    }
    resized();
}

void RackView::refresh()
{
    BoundPanel::refresh();
    const auto views = console.slots (current);
    const bool same = std::equal (views.begin(), views.end(), shownSlots.begin(), shownSlots.end(), [] (const auto& v, std::uint64_t id) { return v.id == id; });
    if (! same)
        rebuildRows();
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i]->refresh (views[i], views.size());

    emptyHint.setVisible (rows.empty());
    rackBypass.setCurrent (console.rackState (current).bypass);
    if (current.kind == RackId::Kind::fx)
    {
        const auto& bus = console.state().fx[(size_t) current.index];
        busOn.setCurrent (bus.on);
        send->knob.setCurrent (bus.sendDb);
        toMix->knob.setCurrent (bus.returnToMixDb);
        toAux->knob.setCurrent (bus.returnToAuxDb);
    }
    const auto& live = console.liveRack (current);
    const auto rate = console.engine().sampleRate();
    info.setText (utf8 ("Chaîne : CPU ") + juce::String (live.cpuLoad() * 100.0f, 1) + " %"
                      + (rate > 0 ? utf8 ("  ·  latence ") + juce::String (1000.0 * live.latencySamples() / rate, 1) + " ms" : juce::String()),
                  juce::dontSendNotification);
}

void RackView::resized()
{
    auto area = getLocalBounds().reduced (10, 8);
    auto top = area.removeFromTop (28);
    detach.setBounds (top.removeFromRight (78));
    top.removeFromRight (6);
    globalBypass.setBounds (top.removeFromRight (112));
    top.removeFromRight (6);
    rackChooser.setBounds (top);
    area.removeFromTop (6);

    if (current.kind == RackId::Kind::fx)
    {
        auto bus = area.removeFromTop (62);
        for (auto* k : { &send, &toMix, &toAux })
            if (*k != nullptr)
                (*k)->setBounds (bus.removeFromLeft (64));
        busOn.setBounds (bus.removeFromLeft (52).withSizeKeepingCentre (44, 22));
        rackBypass.setBounds (bus.removeFromRight (76).withSizeKeepingCentre (76, 22));
        area.removeFromTop (4);
        info.setBounds (area.removeFromTop (18));
    }
    else
    {
        auto row = area.removeFromTop (24);
        rackBypass.setBounds (row.removeFromRight (76));
        info.setBounds (row);
    }
    area.removeFromTop (4);
    add.setBounds (area.removeFromBottom (30));
    area.removeFromBottom (6);
    viewport.setBounds (area);
    emptyHint.setBounds (area.removeFromTop (60));
    rowHolder.setSize (viewport.getWidth() - (kRowHeight * (int) rows.size() > viewport.getHeight() ? viewport.getScrollBarThickness() : 0), kRowHeight * (int) rows.size());
    for (size_t i = 0; i < rows.size(); ++i)
    {
        rows[i]->setBounds (0, (int) i * kRowHeight, rowHolder.getWidth(), kRowHeight);
        rows[i]->resized(); // le retrait d'une branche parallèle peut avoir changé
    }
}

void RackView::paint (juce::Graphics& g)
{
    g.fillAll (colour::section);
    g.setColour (colour::line);
    g.drawVerticalLine (0, 0.0f, (float) getHeight());
}

void RackView::chooseRack()
{
    juce::PopupMenu menu, pre, post;
    const auto addTo = [this] (juce::PopupMenu& m, RackId id)
    {
        const auto count = console.rackState (id).slots.size();
        m.addItem (describe (id) + (count > 0 ? "  (" + juce::String (count) + ")" : juce::String()), true, id == current, [this, id] { show (id); });
    };
    for (const auto id : allRacks())
        addTo (id.kind == RackId::Kind::channelPre ? pre : id.kind == RackId::Kind::channelPost ? post : menu, id);
    menu.addSeparator();
    menu.addSubMenu (utf8 ("Inserts pré-fader"), pre);
    menu.addSubMenu ("Inserts post-fader", post);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (rackChooser));
}

void RackView::showAddMenu()
{
    juce::PopupMenu menu, builtIn;
    for (int p = 0; p < spec::kNumPrograms; ++p)
        builtIn.addItem (juce::String (p + 1) + "  " + spec::kProgramNames[(size_t) p], [this, p]
        {
            SlotState s;
            s.program = p;
            console.addSlot (current, s);
        });
    menu.addSubMenu ("Effets internes", builtIn);
    menu.addSeparator();

    // Plugins groupés par fabricant. Les instruments n'ont pas leur place dans une chaîne d'effets.
    std::map<juce::String, juce::PopupMenu> makers;
    for (const auto& p : host.catalog().plugins())
        if (! p.isInstrument)
            makers[p.manufacturerName.isEmpty() ? "Autres" : p.manufacturerName].addItem (p.name + (p.pluginFormatName == "VST" ? "  (VST2)" : ""),
                                                                                      [this, p] { console.addSlot (current, PluginHost::slotFor (p)); });
    for (auto& [maker, plugins] : makers)
        menu.addSubMenu (maker, plugins);
    if (makers.empty())
        menu.addItem (host.scanner().progress().running ? utf8 ("Analyse des plugins en cours...") : utf8 ("Aucun plugin trouvé : voir Réglages > Plugins"), false, false, nullptr);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (add));
}
} // namespace c1202::ui
