#include "MasterSection.h"

namespace c1202::ui
{
namespace
{
ValueControl::Range programRange()
{
    constexpr float last = (float) (spec::kNumPrograms - 1);
    return { [] (float p) { return std::round (p * last); }, [] (float v) { return v / last; },
             [] (float v) { return juce::String ((int) v + 1) + utf8 (" · ") + spec::kProgramNames[(size_t) v]; }, 0.0f };
}

ValueControl::Range percent()
{
    auto r = ValueControl::linear (0.0f, 1.0f, 0.5f, {});
    r.text = [] (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + " %"; };
    return r;
}

void drawBox (juce::Graphics& g, juce::Rectangle<int> box, const juce::String& title)
{
    const auto area = box.toFloat();
    g.setColour (colour::section);
    g.fillRoundedRectangle (area, 5.0f);
    g.setColour (colour::line);
    g.drawRoundedRectangle (area.reduced (0.5f), 5.0f, 1.0f);
    g.setColour (colour::silkscreen);
    g.setFont (font (11.0f, true));
    g.drawText (title, box.removeFromTop (18), juce::Justification::centred);
}
} // namespace

MasterSection::MasterSection (ConsoleController& c)
    : BoundPanel (c),
      phantom ("+48V", utf8 ("Témoin +48 V : à commuter sur votre interface audio, aucun pilote ne permet de le faire d'ici"), colour::ledRed),
      fxOn ("ON", "Effet en service", colour::ledGreen),
      mainMute ("MUTE", "Couper L MIX R", colour::ledRed),
      usbMute ("MUTE", "Couper le retour USB / 2-TRACK", colour::ledRed),
      program ("1 – 16", utf8 ("Programme d'effet"), programRange(), colour::knobMaster),
      parameter ("PARAMETER", "PARAMETER", percent(), colour::knobMaster),
      auxSend ("AUX SEND", "AUX SEND", ValueControl::send (0.0f), colour::knobAux),
      fxSend ("FX SEND", "FX SEND", ValueControl::send (0.0f), colour::knobFx),
      fxToAux ("RTN TO AUX", "FX RETURN TO AUX", ValueControl::send(), colour::knobAux),
      fxToMix ("RTN TO MIX", "FX RETURN TO MIX", ValueControl::send (0.0f), colour::knobFx),
      phones ("LEVEL", "PHONES / CTRL ROOM", ValueControl::fader(), colour::knobMaster),
      usbLevel ("LEVEL", "Retour USB / 2-TRACK", ValueControl::fader(), colour::knobMaster),
      mainFader ("L MIX R", juce::Colour (0xffd64a3a)),
      fxRoutes (c, "Retour FX", {}, 4),
      usbRoutes (c, "Retour USB", {}, 4)
{
    program.setComponentID ("program");
    program.knob.setName ("program");
    fxOn.setName ("fxOn");

    bind (phantom, [] (auto& s) -> auto& { return s.master.phantom48V; });
    bind (fxOn, [] (auto& s) -> auto& { return s.fx[0].on; });
    bind (auxSend, [] (auto& s) -> auto& { return s.master.auxSendDb; });
    bind (fxSend, [] (auto& s) -> auto& { return s.fx[0].sendDb; });
    bind (fxToAux, [] (auto& s) -> auto& { return s.fx[0].returnToAuxDb; });
    bind (fxToMix, [] (auto& s) -> auto& { return s.fx[0].returnToMixDb; });
    bind (phones, [] (auto& s) -> auto& { return s.buses[(size_t) s.master.monitorBus].gainDb; });
    bind (usbLevel, [] (auto& s) -> auto& { return s.usbReturn.gainDb; });
    bind (usbMute, [] (auto& s) -> auto& { return s.usbReturn.mute; });
    bind (mainFader, [] (auto& s) -> auto& { return s.buses[(size_t) s.master.mainBus].gainDb; });
    bind (mainMute, [] (auto& s) -> auto& { return s.buses[(size_t) s.master.mainBus].mute; });

    program.knob.onEdit   = [this] (float v) { editConsoleEffect ((int) v, -1.0f); };
    parameter.knob.onEdit = [this] (float v) { editConsoleEffect (-1, v); };
    programName.setJustificationType (juce::Justification::centred);
    programName.setFont (font (14.0f, true));
    programName.setColour (juce::Label::backgroundColourId, juce::Colour (0xff0d1a12));
    programName.setColour (juce::Label::textColourId, colour::ledGreen);

    openFxRack.setTooltip (utf8 ("Ouvrir la chaîne d'effets du bus FX 1"));
    openFxRack.onClick     = [this] { if (onOpenRack) onOpenRack ({ RackId::Kind::fx, 0 }); };
    openMasterRack.setTooltip (utf8 ("Effets en insert sur L MIX R"));
    openMasterRack.setColour (juce::TextButton::buttonOnColourId, colour::knobFx);
    openMasterRack.onClick = [this] { if (onOpenRack) onOpenRack ({ RackId::Kind::master, 0 }); };

    for (auto* child : std::initializer_list<juce::Component*> { &power, &signal, &programName, &program, &parameter, &mainMeter, &openFxRack, &openMasterRack })
        addAndMakeVisible (child);
    addChildComponent (fxRoutes);
    addChildComponent (usbRoutes);

    for (size_t b = 0; b < buses.size(); ++b)
    {
        auto& row = buses[b];
        const auto name = juce::String ("Bus ") + kBusNames[b];
        row.name.setButtonText (kBusNames[b]);
        row.name.setTooltip (name + utf8 (" : choisir son rôle"));
        row.name.onClick = [this, b] { showBusMenu ((int) b); };
        row.gain = std::make_unique<Knob> (name, ValueControl::fader(), colour::knobMaster);
        row.mute = std::make_unique<LedButton> ("M", "Couper le bus " + juce::String (kBusNames[b]), colour::ledRed);
        bind (*row.gain, [b] (auto& s) -> auto& { return s.buses[b].gainDb; });
        bind (*row.mute, [b] (auto& s) -> auto& { return s.buses[b].mute; });
        addChildComponent (row.name);
        addChildComponent (row.meter);
        row.gain->setVisible (false);
        row.mute->setVisible (false);
    }
}

void MasterSection::editConsoleEffect (int newProgram, float newParameter)
{
    if (const auto slot = console.consoleEffectSlot())
    {
        const auto& s = console.rackState ({ RackId::Kind::fx, 0 }).slots[*slot];
        console.setSlotProgram ({ RackId::Kind::fx, 0 }, *slot, newProgram >= 0 ? newProgram : s.program, newParameter >= 0.0f ? newParameter : s.parameter);
    }
}

void MasterSection::setExtended (bool e)
{
    extended = e;
    fxRoutes.setVisible (e);
    usbRoutes.setVisible (e);
    for (auto& row : buses)
        for (auto* child : std::initializer_list<juce::Component*> { &row.name, row.gain.get(), row.mute.get(), &row.meter })
            child->setVisible (e);
    resized();
}

void MasterSection::refresh()
{
    BoundPanel::refresh();
    const auto& state = console.state();
    const auto slot = console.consoleEffectSlot();
    for (auto* k : { &program, &parameter })
        k->setEnabled (slot.has_value());
    if (slot)
    {
        const auto& s = console.rackState ({ RackId::Kind::fx, 0 }).slots[*slot];
        program.knob.setCurrent ((float) s.program);
        parameter.knob.setCurrent (s.parameter);
        programName.setText (juce::String (s.program + 1).paddedLeft ('0', 2) + "  " + spec::kProgramNames[(size_t) s.program], juce::dontSendNotification);
    }
    else
        programName.setText (utf8 ("RACK VST"), juce::dontSendNotification);

    power.setOn (console.status().state == RouterState::running);
    signal.setOn (console.engine().readFxPeak (0) > 0.003f);
    openMasterRack.setToggleState (! state.master.insert.slots.empty(), juce::dontSendNotification);

    const auto& levels = console.levels().buses;
    const auto& main = levels[(size_t) state.master.mainBus];
    mainMeter.push (main.left, main.right);
    if (extended)
    {
        fxRoutes.refresh();
        usbRoutes.refresh();
        for (size_t b = 0; b < buses.size(); ++b)
        {
            buses[b].meter.push (levels[b].left, levels[b].right);
            const auto bus = (int) b;
            const auto role = bus == state.master.mainBus ? " MIX" : bus == state.master.monitorBus ? " PHONES" : bus == state.master.auxBus ? " AUX" : "";
            buses[b].name.setButtonText (juce::String (kBusNames[b]) + role);
        }
    }
}

void MasterSection::resized()
{
    auto area = getLocalBounds().reduced (6, 4);
    busBox = extended ? area.removeFromRight (kBusColumnWidth - 6) : juce::Rectangle<int>();
    if (extended)
    {
        area.removeFromRight (6);
        auto rows = busBox.withTrimmedTop (20).reduced (5, 0).withTrimmedBottom (5);
        const int h = rows.getHeight() / kNumBuses;
        for (auto& row : buses)
        {
            auto r = rows.removeFromTop (h).reduced (0, 2);
            row.meter.setBounds (r.removeFromRight (22));
            r.removeFromRight (4);
            row.name.setBounds (r.removeFromTop (18));
            row.mute->setBounds (r.removeFromRight (24).withSizeKeepingCentre (22, 20));
            row.gain->setBounds (r);
        }
    }

    auto right = area.removeFromRight (area.getWidth() / 2 - 2);
    area.removeFromRight (4);

    // Colonne de gauche : effets, retours, USB.
    fxBox = area.removeFromTop (186);
    auto fxArea = fxBox.reduced (6).withTrimmedTop (13);
    programName.setBounds (fxArea.removeFromTop (24));
    fxArea.removeFromTop (4);
    auto knobs = fxArea.removeFromTop (74);
    program.setBounds (knobs.removeFromLeft (knobs.getWidth() / 2));
    parameter.setBounds (knobs);
    fxArea.removeFromTop (4);
    auto fxRow = fxArea.removeFromTop (22);
    fxOn.setBounds (fxRow.removeFromLeft (44).reduced (1));
    fxRow.removeFromLeft (8);
    signal.setBounds (fxRow);
    fxArea.removeFromTop (4);
    openFxRack.setBounds (fxArea.removeFromTop (22));

    area.removeFromTop (6);
    returnBox = area.removeFromTop (extended ? 222 : 176);
    auto ret = returnBox.reduced (6).withTrimmedTop (14);
    auto top = ret.removeFromTop (70), bottom = ret.removeFromTop (70);
    auxSend.setBounds (top.removeFromLeft (top.getWidth() / 2));
    fxSend.setBounds (top);
    fxToAux.setBounds (bottom.removeFromLeft (bottom.getWidth() / 2));
    fxToMix.setBounds (bottom);
    fxRoutes.setBounds (ret.withTrimmedTop (4));

    area.removeFromTop (6);
    usbBox = area.removeFromTop (extended ? 146 : 100);
    auto usb = usbBox.reduced (6).withTrimmedTop (14);
    auto usbRow = usb.removeFromTop (66);
    usbLevel.setBounds (usbRow.removeFromLeft (usbRow.getWidth() / 2));
    usbMute.setBounds (usbRow.withSizeKeepingCentre (48, 22));
    usbRoutes.setBounds (usb.withTrimmedTop (4));

    // Colonne de droite : témoins, afficheur, écoute, fader général.
    auto lights = right.removeFromTop (24);
    phantom.setBounds (lights.removeFromLeft (52).reduced (1));
    lights.removeFromLeft (8);
    power.setBounds (lights);
    right.removeFromTop (4);
    mainMeter.setBounds (right.removeFromTop (190).withSizeKeepingCentre (44, 190));
    right.removeFromTop (6);
    monitorBox = right.removeFromTop (92);
    phones.setBounds (monitorBox.reduced (6).withTrimmedTop (12).withSizeKeepingCentre (72, 66));
    right.removeFromTop (6);
    openMasterRack.setBounds (right.removeFromTop (22).reduced (18, 0));
    right.removeFromTop (4);
    mainMute.setBounds (right.removeFromTop (22).withSizeKeepingCentre (54, 20));
    right.removeFromBottom (18);
    mainFader.setBounds (right.withSizeKeepingCentre (80, right.getHeight()));
}

void MasterSection::paint (juce::Graphics& g)
{
    g.fillAll (colour::chassis);
    drawBox (g, fxBox, "DIGITAL EFFECTS");
    drawBox (g, returnBox, "SENDS / RETURNS");
    drawBox (g, usbBox, "USB / 2-TRACK IN");
    drawBox (g, monitorBox, "PHONES / CTRL ROOM");
    if (extended)
        drawBox (g, busBox, "BUS");

    g.setColour (colour::silkscreen);
    g.setFont (font (13.0f, true));
    g.drawText ("L  MIX  R", mainFader.getBounds().withTop (mainFader.getBottom()).withHeight (18).expanded (20, 0), juce::Justification::centred);

    // Échelle de l'afficheur.
    g.setFont (font (9.0f));
    const auto m = mainMeter.getBounds().toFloat().reduced (0, 2);
    const float h = m.getHeight() / (float) spec::kNumMeterLeds;
    g.setColour (colour::dim);
    for (int i = 0; i < spec::kNumMeterLeds; ++i)
        g.drawText (i == spec::kNumMeterLeds - 1 ? juce::String ("CLIP") : juce::String (juce::roundToInt (spec::kMeterThresholdsDb[(size_t) i])).replaceCharacter ('-', (juce::juce_wchar) 0x2212),
                    juce::Rectangle<float> (m.getX() - 34.0f, m.getBottom() - (float) (i + 1) * h, 30.0f, h), juce::Justification::centredRight);

    // Le nom reste sous les boîtes, là où la console porte son modèle.
    auto badge = usbBox.withTop (usbBox.getBottom()).withBottom (getHeight() - 8);
    if (badge.getHeight() > 60)
    {
        g.setColour (colour::silkscreen);
        g.setFont (font (30.0f, true));
        g.drawText ("1202", badge.withTrimmedBottom (badge.getHeight() / 2), juce::Justification::centredBottom);
        g.setColour (colour::accent);
        g.setFont (font (15.0f, true));
        g.drawText ("FX  USB", badge.withTrimmedTop (badge.getHeight() / 2), juce::Justification::centredTop);
    }
}

void MasterSection::showBusMenu (int bus)
{
    const auto& m = console.state().master;
    const auto assign = [this, bus] (int MasterState::* role) { return [this, bus, role] { console.edit ([&] (ConsoleState& s) { s.master.*role = bus; }); }; };
    juce::PopupMenu menu;
    menu.addSectionHeader (juce::String ("Bus ") + kBusNames[(size_t) bus]);
    menu.addItem ("Sortie principale (L MIX R)", true, m.mainBus == bus, assign (&MasterState::mainBus));
    menu.addItem ("PHONES / CTRL ROOM", true, m.monitorBus == bus, assign (&MasterState::monitorBus));
    menu.addItem ("AUX SEND", true, m.auxBus == bus, assign (&MasterState::auxBus));
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (buses[(size_t) bus].name));
}
} // namespace c1202::ui
