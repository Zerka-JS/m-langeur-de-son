#include "MixerColumn.h"

#include "ChannelStrip.h"
#include "LatencyPanel.h"
#include "MediaUi.h"

namespace c1202::ui
{
namespace
{
constexpr int kInput = 22, kSends = 95, kTone = 92, kRoutes = 38, kPan = 46, kLights = 18, kValue = 18, kName = 28, kGap = 5;
constexpr int kFixed = kInput + kSends + kTone + kRoutes + kPan + kLights + kValue + kName + 8 * kGap;

const juce::Colour kUsbTint { 0xff4db6a5 }, kFxTint { 0xffd0634f }, kMasterTint { 0xffd9b44a };

juce::String channelPrefix (int channel) { return "Voie " + juce::String (spec::kChannelNames[(size_t) channel]) + utf8 (" · "); }

juce::String inputName (const ConsoleController& console, int strip)
{
    if (isInternalStrip (console, strip))
        return "Interne";
    static constexpr std::array<const char*, kNumVirtualStrips> virtualNames { "VAIO", "VAIO AUX", "VAIO 3" };
    return strip == kUnassigned ? utf8 ("Sans entrée") : strip < kNumHardwareStrips ? utf8 ("Entrée ") + juce::String (strip + 1) : juce::String (virtualNames[(size_t) (strip - kNumHardwareStrips)]);
}

void setUpCaption (juce::Label& label, const juce::String& text)
{
    label.setText (text, juce::dontSendNotification);
    label.setFont (font (11.0f));
    label.setColour (juce::Label::textColourId, colour::dim);
    label.setJustificationType (juce::Justification::centred);
}
} // namespace

// --- Base -----------------------------------------------------------------------------------
MixerColumn::MixerColumn (ConsoleController& c, PluginHost& h, PluginWindows& w, const juce::String& columnName, juce::Colour t,
                          RackId rack, std::optional<RackId> postFader, int meterColumns, juce::Colour faderCap)
    : BoundPanel (c), effects (c, h, w, rack, postFader), fader (columnName + " fader", faderCap), meter (meterColumns), tint (t)
{
    name.setText (columnName, juce::dontSendNotification);
    name.setFont (font (13.5f, true));
    name.setJustificationType (juce::Justification::centred);
    name.setColour (juce::Label::textColourId, juce::Colour (0xff14171a));
    name.setMinimumHorizontalScale (0.75f);
    value.setFont (font (11.5f));
    value.setJustificationType (juce::Justification::centred);
    value.setColour (juce::Label::backgroundColourId, colour::groove);
    value.setTooltip (utf8 ("Niveau du fader : cliquer pour le saisir"));
    value.setEditable (true);
    value.onTextChange = [this] { fader.setFromText (value.getText()); };
    for (auto* child : std::initializer_list<juce::Component*> { &effects, &fader, &meter, &value, &name })
        addAndMakeVisible (child);
}

void MixerColumn::refresh()
{
    BoundPanel::refresh();
    effects.refresh();
    if (! value.isBeingEdited())
        value.setText (fader.getTextFromValue (fader.getValue()), juce::dontSendNotification);
}

void MixerColumn::place (juce::Rectangle<int> row, std::initializer_list<juce::Component*> items)
{
    const int w = row.getWidth() / (int) items.size();
    for (auto* item : items)
        item->setBounds (row.removeFromLeft (w).reduced (1, 0));
}

void MixerColumn::resized()
{
    auto area = getLocalBounds().reduced (3, 0).withTrimmedTop (5);
    name.setBounds (getLocalBounds().removeFromBottom (kName));
    area.removeFromBottom (kName + kGap);

    const int flexible = getHeight() - kFixed;
    size_t line = 0;
    const auto section = [&] (int height, bool withLine = true)
    {
        const auto s = area.removeFromTop (height);
        area.removeFromTop (kGap);
        if (withLine)
            separators[line++] = area.getY() - kGap / 2 - 1;
        return s;
    };
    Sections s;
    s.input = section (kInput, false);
    effects.setBounds (section (std::max (4 * kInput, flexible * 45 / 100), false));
    s.sends  = section (kSends);
    s.tone   = section (kTone);
    s.routes = section (kRoutes);
    s.pan    = section (kPan, false);
    s.lights = section (kLights, false);
    value.setBounds (area.removeFromBottom (kValue));
    area.removeFromBottom (2);
    meter.setBounds (area.removeFromRight (std::max (14, getWidth() / 6)));
    fader.setBounds (area);
    meter.setTravel (fader.getPositionOfValue (1.0), fader.getPositionOfValue (0.0));
    layOut (s);
}

void MixerColumn::paint (juce::Graphics& g)
{
    g.fillAll (colour::strip);
    g.setColour (colour::line.withAlpha (0.7f));
    for (const int y : separators)
        if (y > 0)
            g.drawHorizontalLine (y, 6.0f, (float) (getWidth() - 6));
    g.setColour (tint);
    g.fillRect (getLocalBounds().removeFromTop (3));
    const auto plate = name.getBounds().toFloat();
    const auto shade = tint.withMultipliedAlpha (name.getAlpha());
    g.setGradientFill ({ shade.brighter (0.1f), 0.0f, plate.getY(), shade.darker (0.15f), 0.0f, plate.getBottom(), false });
    g.fillRect (plate);
}

// --- Voie -----------------------------------------------------------------------------------
ChannelColumn::ChannelColumn (ConsoleController& c, PluginHost& h, PluginWindows& w, int ch)
    : MixerColumn (c, h, w, "Voie " + juce::String (spec::kChannelNames[(size_t) ch]), channelTint (ch),
                   { RackId::Kind::channelPre, ch }, RackId { RackId::Kind::channelPost, ch }),
      channel (ch), stereo (spec::isStereoChannel (ch)),
      pad ("PAD", channelPrefix (ch) + utf8 ("atténuateur −20 dB"), colour::ledYellow),
      lowCut ("80Hz", channelPrefix (ch) + utf8 ("coupe-bas 80 Hz"), colour::ledYellow),
      usb ("USB", channelPrefix (ch) + utf8 ("source LINE ou USB"), colour::ledBlue),
      pre ("PRE", channelPrefix (ch) + utf8 ("départ AUX avant (allumé) ou après le fader"), colour::ledYellow),
      mute ("MUTE", channelPrefix (ch) + "couper", colour::ledRed),
      solo ("SOLO", channelPrefix (ch) + "solo", colour::ledYellow),
      pfl ("PFL", channelPrefix (ch) + utf8 ("écoute avant fader dans le casque"), colour::ledGreen),
      aux ("AUX", channelPrefix (ch) + utf8 ("départ AUX"), ValueControl::send(), colour::knobAux),
      gain ("GAIN", channelPrefix (ch) + "GAIN", ValueControl::linear (spec::kGainMinDb, spec::kGainMaxDb, spec::kGainDefaultDb, "dB"), colour::knobGain),
      high ("HIGH", channelPrefix (ch) + "HIGH 12 kHz", ValueControl::linear (-spec::kEqRangeDb, spec::kEqRangeDb, 0.0f, "dB"), colour::knobEq),
      mid ("MID", channelPrefix (ch) + "MID 1 kHz", ValueControl::linear (-spec::kEqRangeDb, spec::kEqRangeDb, 0.0f, "dB"), colour::knobEq),
      low ("LOW", channelPrefix (ch) + "LOW 80 Hz", ValueControl::linear (-spec::kEqRangeDb, spec::kEqRangeDb, 0.0f, "dB"), colour::knobEq),
      pan (stereo ? "BAL" : "PAN", channelPrefix (ch) + (stereo ? "balance" : "panoramique"), ValueControl::pan(), colour::knobPan),
      peak ("PEAK", colour::ledRed),
      routes (c, "Voie " + juce::String (spec::kChannelNames[(size_t) ch]), Routes { (size_t) ch }, 4)
{
    const auto i = (size_t) channel;
    bind (gain, [i] (auto& s) -> auto& { return s.channels[i].gainDb; });
    bind (high, [i] (auto& s) -> auto& { return s.channels[i].eqHighDb; });
    bind (low, [i] (auto& s) -> auto& { return s.channels[i].eqLowDb; });
    if (stereo)
        bind (usb, [i] (auto& s) -> auto& { return s.channels[i].usbInput; });
    else
    {
        bind (mid, [i] (auto& s) -> auto& { return s.channels[i].eqMidDb; });
        bind (pad, [i] (auto& s) -> auto& { return s.channels[i].pad; });
        bind (lowCut, [i] (auto& s) -> auto& { return s.channels[i].lowCut; });
    }
    bind (aux, [i] (auto& s) -> auto& { return s.channels[i].auxDb; });
    bind (pre, [i] (auto& s) -> auto& { return s.channels[i].auxPreFader; });
    bind (pan, [i] (auto& s) -> auto& { return s.channels[i].pan; });
    bind (mute, [i] (auto& s) -> auto& { return s.channels[i].mute; });
    bind (solo, [i] (auto& s) -> auto& { return s.channels[i].solo; });
    bind (pfl, [i] (auto& s) -> auto& { return s.channels[i].pfl; });
    bind (fader, [i] (auto& s) -> auto& { return s.channels[i].faderDb; });
    for (size_t b = 0; b < fx.size(); ++b)
    {
        const auto label = "FX " + juce::String ((int) b + 1);
        fx[b] = std::make_unique<SendBar> (label, channelPrefix (ch) + utf8 ("départ ") + label, ValueControl::send(), colour::knobFx);
        bind (*fx[b], [i, b] (auto& s) -> auto& { return s.channels[i].fxDb[b]; });
    }
    input.setTooltip (utf8 ("Choisir l'entrée de cette colonne"));
    input.setColour (juce::TextButton::buttonColourId, colour::section);
    input.onClick = [this] { channelInputMenu (console, channel).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (input)); };
    name.setEditable (false, true);
    name.setTooltip ("Double-clic : renommer");
    name.onTextChange = [this] { console.edit ([&] (ConsoleState& s) { s.channels[(size_t) channel].name = name.getText().trim().toStdString(); }); };
    for (auto* child : std::initializer_list<juce::Component*> { &input, &peak, &routes })
        addAndMakeVisible (child);
}

void ChannelColumn::refresh()
{
    MixerColumn::refresh();
    routes.refresh();
    const auto& state = console.state().channels[(size_t) channel];
    const bool connected = state.strip != kUnassigned;
    if (! name.isBeingEdited())
        name.setText (state.name.empty() ? juce::String (spec::kChannelNames[(size_t) channel]) : utf8 (state.name), juce::dontSendNotification);
    if (const auto text = inputName (console, state.strip) + utf8 (" ▾"); input.getButtonText() != text)
    {
        input.setButtonText (text);
        input.setTooltip (isInternalStrip (console, state.strip) ? internalStripNote (console) : utf8 ("Choisir l'entrée de cette colonne"));
    }
    if (const float alpha = connected ? 1.0f : 0.45f; std::abs (name.getAlpha() - alpha) > 0.01f)
    {
        name.setAlpha (alpha);
        repaint();
    }

    const auto level = connected ? console.levels().strips[(size_t) state.strip] : StereoLevel {};
    meter.push (level.left, level.right);
    const auto now = juce::Time::getMillisecondCounter();
    if (console.engine().readChannelPeak (channel) > dbToGain (spec::kPeakLedDb))
        peakSince = now;
    peak.setOn (peakSince != 0 && now - peakSince < 300);
}

void ChannelColumn::layOut (Sections s)
{
    input.setBounds (s.input);
    auto auxRow = s.sends.removeFromTop (kSendRow).reduced (0, 1);
    pre.setBounds (auxRow.removeFromRight (30));
    auxRow.removeFromRight (2);
    aux.setBounds (auxRow);
    for (auto& f : fx)
        f->setBounds (s.sends.removeFromTop (kSendRow).reduced (0, 1));

    auto top = s.tone.removeFromTop (48);
    gain.setBounds (top.removeFromLeft (top.getWidth() / 2));
    auto switches = top.reduced (2, 4);
    if (stereo)
        usb.setBounds (switches.withSizeKeepingCentre (switches.getWidth(), 20));
    else
    {
        pad.setBounds (switches.removeFromTop (switches.getHeight() / 2).reduced (0, 1));
        lowCut.setBounds (switches.reduced (0, 1));
    }
    if (stereo)
        place (s.tone, { &high, &low });
    else
        place (s.tone, { &high, &mid, &low });
    routes.setBounds (s.routes);
    pan.setBounds (s.pan.removeFromLeft (s.pan.getWidth() / 2));
    mute.setBounds (s.pan.removeFromTop (s.pan.getHeight() / 2).reduced (1));
    solo.setBounds (s.pan.reduced (1));
    pfl.setBounds (s.lights.removeFromLeft (s.lights.getWidth() * 2 / 5).reduced (1, 0));
    peak.setBounds (s.lights.withTrimmedLeft (2));
}

// --- Retour USB -----------------------------------------------------------------------------
UsbColumn::UsbColumn (ConsoleController& c, PluginHost& h, PluginWindows& w)
    : MixerColumn (c, h, w, "USB / 2-TRACK", kUsbTint, { RackId::Kind::usbReturn, 0 }),
      mute ("MUTE", "Couper le retour USB / 2-TRACK", colour::ledRed), routes (c, "Retour USB", {}, 4)
{
    bind (fader, [] (auto& s) -> auto& { return s.usbReturn.gainDb; });
    bind (mute, [] (auto& s) -> auto& { return s.usbReturn.mute; });
    setUpCaption (input, {});
    addAndMakeVisible (input);
    addAndMakeVisible (routes);
}

void UsbColumn::refresh()
{
    MixerColumn::refresh();
    routes.refresh();
    const int strip = console.state().usbReturn.strip;
    input.setText (inputName (console, strip), juce::dontSendNotification);
    input.setTooltip (isInternalStrip (console, strip) ? internalStripNote (console) : juce::String());
    const auto level = strip != kUnassigned ? console.levels().strips[(size_t) strip] : StereoLevel {};
    meter.push (level.left, level.right);
}

void UsbColumn::layOut (Sections s)
{
    input.setBounds (s.input);
    routes.setBounds (s.routes);
    mute.setBounds (s.pan.withTrimmedLeft (s.pan.getWidth() / 2).removeFromTop (s.pan.getHeight() / 2).reduced (1));
}

// --- Bus d'effets ---------------------------------------------------------------------------
FxColumn::FxColumn (ConsoleController& c, PluginHost& h, PluginWindows& w, int b)
    : MixerColumn (c, h, w, "FX " + juce::String (b + 1), kFxTint, { RackId::Kind::fx, b }, {}, 1), bus (b),
      toAux ("VERS AUX", "FX " + juce::String (b + 1) + " retour vers AUX", ValueControl::send(), colour::knobAux),
      send ("SEND", "FX " + juce::String (b + 1) + utf8 (" niveau général des départs"), ValueControl::send (0.0f), colour::knobFx),
      parameter ("PARAM", "FX " + juce::String (b + 1) + utf8 (" PARAMETER de l'effet interne"), ValueControl::percent(), colour::knobMaster),
      mute ("MUTE", "Couper FX " + juce::String (b + 1), colour::ledRed),
      routes (c, "FX " + juce::String (b + 1), Routes { (size_t) b }, 4)
{
    const auto i = (size_t) bus;
    bind (toAux, [i] (auto& s) -> auto& { return s.fx[i].returnToAuxDb; });
    bind (send, [i] (auto& s) -> auto& { return s.fx[i].sendDb; });
    // Le fader va jusqu'à -60 dB, un retour jusqu'à « coupé » : son minimum coupe vraiment.
    fader.onEdit = [this, i] (float db) { console.edit ([&] (ConsoleState& s) { s.fx[i].returnToMixDb = db <= kFaderMinDb ? kOffDb : db; }); };
    follow ([this, i] (const ConsoleState& s) { fader.setCurrent (s.fx[i].returnToMixDb); });
    mute.onEdit = [this, i] (bool muted) { console.edit ([&] (ConsoleState& s) { s.fx[i].on = ! muted; }); };
    follow ([this, i] (const ConsoleState& s) { mute.setCurrent (! s.fx[i].on); });
    parameter.knob.onEdit = [this] (float v)
    {
        const RackId rack { RackId::Kind::fx, bus };
        if (const auto slot = builtInSlot())
            console.setSlotProgram (rack, *slot, console.rackState (rack).slots[*slot].program, v);
    };
    setUpCaption (input, "Bus d'effets");
    for (auto* child : std::initializer_list<juce::Component*> { &input, &parameter, &mute, &routes })
        addAndMakeVisible (child);
}

std::optional<size_t> FxColumn::builtInSlot() const
{
    const auto& slots = console.state().fx[(size_t) bus].rack.slots;
    const auto it = std::find_if (slots.begin(), slots.end(), [] (const SlotState& s) { return s.kind == SlotState::Kind::builtInFx; });
    return it == slots.end() ? std::nullopt : std::optional ((size_t) (it - slots.begin()));
}

void FxColumn::refresh()
{
    MixerColumn::refresh();
    routes.refresh();
    const auto slot = builtInSlot();
    parameter.setVisible (slot.has_value());
    if (slot)
        parameter.knob.setCurrent (console.state().fx[(size_t) bus].rack.slots[*slot].parameter);
    meter.push (console.engine().readFxPeak (bus));
}

void FxColumn::layOut (Sections s)
{
    input.setBounds (s.input);
    toAux.setBounds (s.sends.removeFromTop (kSendRow).reduced (0, 1));
    place (s.tone.withSizeKeepingCentre (s.tone.getWidth(), 56), { &send, &parameter });
    routes.setBounds (s.routes);
    mute.setBounds (s.pan.withTrimmedLeft (s.pan.getWidth() / 2).removeFromTop (s.pan.getHeight() / 2).reduced (1));
}

// --- Master ---------------------------------------------------------------------------------
MasterColumn::MasterColumn (ConsoleController& c, PluginHost& h, PluginWindows& w)
    : MixerColumn (c, h, w, "L MIX R", kMasterTint, { RackId::Kind::master, 0 }, {}, 2, juce::Colour (0xffd64a3a)),
      auxSend ("AUX SEND", "AUX SEND", ValueControl::send (0.0f), colour::knobAux),
      phones ("CASQUE", "PHONES / CTRL ROOM", ValueControl::fader(), colour::accent),
      phantom ("+48V", utf8 ("Témoin +48 V : à commuter sur votre interface audio, aucun pilote ne permet de le faire d'ici"), colour::ledRed),
      bypassAll ("SANS EFFETS", utf8 ("Contourner tous les effets, dans toutes les colonnes"), colour::ledRed),
      mute ("MUTE", "Couper L MIX R", colour::ledRed)
{
    bind (fader, [] (auto& s) -> auto& { return s.buses[(size_t) s.master.mainBus].gainDb; });
    bind (mute, [] (auto& s) -> auto& { return s.buses[(size_t) s.master.mainBus].mute; });
    bind (auxSend, [] (auto& s) -> auto& { return s.master.auxSendDb; });
    phones.onEdit = [this] (float db) { console.edit ([&] (ConsoleState& s) { if (s.master.monitorBus != kUnassigned) s.buses[(size_t) s.master.monitorBus].gainDb = db; }); };
    follow ([this] (const ConsoleState& s)
    {
        phones.setEnabled (s.master.monitorBus != kUnassigned);
        if (s.master.monitorBus != kUnassigned)
            phones.setCurrent (s.buses[(size_t) s.master.monitorBus].gainDb);
    });
    bind (phantom, [] (auto& s) -> auto& { return s.master.phantom48V; });
    bind (bypassAll, [] (auto& s) -> auto& { return s.rackBypass; });
    output.setTooltip (utf8 ("Bus de la sortie principale"));
    output.setColour (juce::TextButton::buttonColourId, colour::section);
    output.onClick = [this]
    {
        juce::PopupMenu menu;
        for (int b = 0; b < kNumBuses; ++b)
            menu.addItem (juce::String ("Bus ") + kBusNames[(size_t) b], console.status().layout.buses[(size_t) b], console.state().master.mainBus == b, [this, b] { console.edit ([&] (ConsoleState& s) { s.master.mainBus = b; }); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (output));
    };
    for (auto* child : std::initializer_list<juce::Component*> { &output, &phones, &power })
        addAndMakeVisible (child);
}

void MasterColumn::refresh()
{
    MixerColumn::refresh();
    const int bus = console.state().master.mainBus;
    if (const auto text = "Sortie " + juce::String (kBusNames[(size_t) bus]) + utf8 (" ▾"); output.getButtonText() != text)
        output.setButtonText (text);
    power.setOn (console.status().state == RouterState::running);
    const auto& level = console.levels().buses[(size_t) bus];
    meter.push (level.left, level.right);
}

void MasterColumn::layOut (Sections s)
{
    output.setBounds (s.input);
    auxSend.setBounds (s.sends.removeFromTop (kSendRow).reduced (0, 1));
    phones.setBounds (s.sends.removeFromTop (kSendRow).reduced (0, 1));
    auto lights = s.tone.removeFromBottom (22);
    phantom.setBounds (lights.removeFromLeft (lights.getWidth() / 2 - 4).reduced (1));
    power.setBounds (lights.withTrimmedLeft (4));
    badge = s.tone;
    bypassAll.setBounds (s.routes.withSizeKeepingCentre (s.routes.getWidth(), 22));
    mute.setBounds (s.pan.withSizeKeepingCentre (s.pan.getWidth() * 2 / 3, 24));
}

void MasterColumn::paint (juce::Graphics& g)
{
    MixerColumn::paint (g);
    g.setColour (colour::silkscreen);
    g.setFont (font (26.0f, true));
    g.drawText ("1202", badge.withTrimmedBottom (badge.getHeight() * 2 / 5), juce::Justification::centredBottom);
    g.setColour (colour::accent);
    g.setFont (font (12.0f, true));
    g.drawText ("FX  USB", badge.withTrimmedTop (badge.getHeight() * 3 / 5), juce::Justification::centredTop);
}

// --- Les huit bus ---------------------------------------------------------------------------
namespace { constexpr int kDelayWidth = 42; }

BusPanel::BusPanel (ConsoleController& c) : BoundPanel (c)
{
    for (size_t b = 0; b < rows.size(); ++b)
    {
        auto& row = rows[b];
        const auto name = juce::String ("Bus ") + kBusNames[b];
        row.name.setTooltip (name + utf8 (" : choisir son rôle, régler son retard et sa correction"));
        row.name.setColour (juce::TextButton::buttonColourId, colour::section);
        row.name.onClick = [this, b] { showMenu ((int) b); };
        row.gain = std::make_unique<Knob> (name, ValueControl::fader(), colour::knobMaster);
        row.mute = std::make_unique<LedButton> ("M", "Couper le bus " + juce::String (kBusNames[b]), colour::ledRed);
        bind (*row.gain, [b] (auto& s) -> auto& { return s.buses[b].gainDb; });
        bind (*row.mute, [b] (auto& s) -> auto& { return s.buses[b].mute; });
        addAndMakeVisible (row.name);
        addAndMakeVisible (row.meter);
        if (b >= (size_t) kNumHardwareBuses)
            continue;
        row.eq = std::make_unique<LedButton> ("EQ", name + " : correction du casque", colour::ledGreen);
        row.eq->onEdit = [this, b] (bool) { console.outputEq ((int) b).hasProfile() ? onToggleEq ((int) b) : onOpenEq ((int) b); };
        addAndMakeVisible (*row.eq);
        row.delay.setColour (juce::TextButton::buttonColourId, colour::section);
        row.delay.setTooltip (utf8 ("Temps que met votre voix du micro à cette sortie, au moins. Cliquez pour le réduire."));
        row.delay.onClick = [this] { onOpenTiming(); };
        addAndMakeVisible (row.delay);
    }
}

void BusPanel::showMenu (int bus)
{
    const auto& m = console.state().master;
    const auto assign = [this, bus] (int MasterState::* role) { return [this, bus, role] { console.edit ([&] (ConsoleState& s) { s.master.*role = bus; }); }; };
    juce::PopupMenu menu;
    menu.addSectionHeader (juce::String ("Bus ") + kBusNames[(size_t) bus]);
    menu.addItem ("Sortie principale (L MIX R)", true, m.mainBus == bus, assign (&MasterState::mainBus));
    menu.addItem ("Casque (PHONES / CTRL ROOM)", true, m.monitorBus == bus, assign (&MasterState::monitorBus));
    menu.addItem ("AUX SEND", true, m.auxBus == bus, assign (&MasterState::auxBus));
    if (bus < kNumHardwareBuses)
    {
        menu.addSeparator();
        menu.addItem (utf8 ("Correction du casque..."), [this, bus] { onOpenEq (bus); });
        menu.addItem ("Retour de la voix...", [this] { onOpenTiming(); });
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (rows[(size_t) bus].name));
}

void BusPanel::refresh()
{
    BoundPanel::refresh();
    const auto& m = console.state().master;
    const auto now = juce::Time::getMillisecondCounter();
    const bool readDelays = now - lastDelays > 250; // change rarement
    if (readDelays)
        lastDelays = now;
    const auto used = readDelays ? console.backend().devicesInUse() : EngineDevices {};
    for (size_t b = 0; b < rows.size(); ++b)
    {
        const auto bus     = (int) b;
        const bool present = console.status().layout.buses[b];
        if (rows[b].eq != nullptr)
        {
            rows[b].eq->setCurrent (console.outputEq (bus).isActive());
            rows[b].eq->setEnabled (present);
        }
        if (readDelays && b < (size_t) kNumHardwareBuses)
        {
            // Sans carte connue, le chiffre ne voudrait rien dire.
            const bool known = present && console.status().isConnected() && (! used.outputs[b].name.empty() || bus == m.mainBus);
            const auto ms    = known ? console.voiceDelay (bus).totalMs() : 0.0;
            rows[b].delay.setVisible (known);
            rows[b].delay.setButtonText (juce::String (juce::roundToInt (ms)) + " ms");
            rows[b].delay.setColour (juce::TextButton::textColourOffId, delayColour (ms));
            if (const int right = rows[b].meter.getX() - 5 - (known ? kDelayWidth : 0); rows[b].name.getRight() != right)
                rows[b].name.setBounds (rows[b].name.getBounds().withRight (right));
        }
        for (auto* child : std::initializer_list<juce::Component*> { &rows[b].name, rows[b].gain.get(), rows[b].mute.get() })
            child->setEnabled (present);
        rows[b].gain->setAlpha (present ? 1.0f : 0.35f);
        const auto text = juce::String (kBusNames[b]) + (! present ? "  absent" : bus == m.mainBus ? "  MIX" : bus == m.monitorBus ? "  CASQUE" : bus == m.auxBus ? "  AUX" : b >= (size_t) kNumHardwareBuses ? "  virtuel" : "");
        if (rows[b].name.getButtonText() != text)
            rows[b].name.setButtonText (text);
        rows[b].meter.push (console.levels().buses[b].left, console.levels().buses[b].right);
    }
}

void BusPanel::resized()
{
    auto area = getLocalBounds().withTrimmedTop (3).withTrimmedBottom (kName).reduced (6, 4);
    const int h = area.getHeight() / kNumBuses;
    for (auto& row : rows)
    {
        auto r = area.removeFromTop (h).reduced (0, 3);
        row.meter.setBounds (r.removeFromRight (20));
        r.removeFromRight (5);
        auto top = r.removeFromTop (20);
        row.delay.setBounds (top.withLeft (top.getRight() - kDelayWidth + 2));
        row.name.setBounds (row.delay.isVisible() && row.eq != nullptr ? top.withTrimmedRight (kDelayWidth) : top);
        auto buttons = r.removeFromRight (26);
        buttons = buttons.withSizeKeepingCentre (24, std::min (buttons.getHeight(), row.eq != nullptr ? 42 : 20));
        row.mute->setBounds (row.eq != nullptr ? buttons.removeFromTop (buttons.getHeight() / 2 - 1) : buttons);
        if (row.eq != nullptr)
            row.eq->setBounds (buttons.withTrimmedTop (2));
        row.gain->setBounds (r.withSizeKeepingCentre (r.getWidth(), std::min (r.getHeight(), 64)));
    }
}

void BusPanel::paint (juce::Graphics& g)
{
    g.fillAll (colour::stripAlt);
    g.setColour (colour::knobMaster);
    g.fillRect (getLocalBounds().removeFromTop (3));
    const auto plate = getLocalBounds().removeFromBottom (kName);
    g.setColour (colour::knobMaster.darker (0.1f));
    g.fillRect (plate);
    g.setColour (juce::Colour (0xff14171a));
    g.setFont (font (13.5f, true));
    g.drawText ("SORTIES", plate, juce::Justification::centred);
}
} // namespace c1202::ui
