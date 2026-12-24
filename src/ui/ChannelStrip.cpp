#include "ChannelStrip.h"

namespace c1202::ui
{
namespace
{
juce::String prefix (int channel) { return "Voie " + juce::String (spec::kChannelNames[(size_t) channel]) + utf8 (" · "); }

juce::String stripName (int strip)
{
    static constexpr std::array<const char*, kNumVirtualStrips> virtualNames { "VAIO", "AUX", "VAIO 3" };
    if (strip < 0)
        return utf8 ("Aucune entrée");
    const auto number = utf8 ("Entrée ") + juce::String (strip + 1);
    return strip < kNumHardwareStrips ? number + utf8 (" (matérielle)") : number + " (virtuelle, " + virtualNames[(size_t) (strip - kNumHardwareStrips)] + ")";
}
} // namespace

ChannelStrip::ChannelStrip (ConsoleController& c, int ch)
    : BoundPanel (c), channel (ch), stereo (spec::isStereoChannel (ch)),
      pad ("PAD", prefix (ch) + utf8 ("atténuateur −20 dB"), colour::ledYellow),
      lowCut ("80Hz", prefix (ch) + utf8 ("coupe-bas 80 Hz"), colour::ledYellow),
      usb ("USB", prefix (ch) + utf8 ("source LINE ou USB"), colour::ledBlue),
      pre ("PRE", prefix (ch) + utf8 ("départ AUX avant (allumé) ou après le fader"), colour::ledYellow),
      mute ("MUTE", prefix (ch) + "couper", colour::ledRed),
      solo ("SOLO", prefix (ch) + "solo", colour::ledYellow),
      pfl ("PFL", prefix (ch) + utf8 ("écoute avant fader dans PHONES / CTRL ROOM"), colour::ledGreen),
      gain ("GAIN", prefix (ch) + "GAIN", ValueControl::linear (spec::kGainMinDb, spec::kGainMaxDb, spec::kGainDefaultDb, "dB"), colour::knobGain),
      high ("HIGH", prefix (ch) + "HIGH 12 kHz", ValueControl::linear (-spec::kEqRangeDb, spec::kEqRangeDb, 0.0f, "dB"), colour::knobEq),
      mid ("MID", prefix (ch) + "MID 1 kHz", ValueControl::linear (-spec::kEqRangeDb, spec::kEqRangeDb, 0.0f, "dB"), colour::knobEq),
      low ("LOW", prefix (ch) + "LOW 80 Hz", ValueControl::linear (-spec::kEqRangeDb, spec::kEqRangeDb, 0.0f, "dB"), colour::knobEq),
      aux ("AUX", prefix (ch) + utf8 ("départ AUX"), ValueControl::send(), colour::knobAux),
      fx ("FX", prefix (ch) + utf8 ("départ FX"), ValueControl::send(), colour::knobFx),
      pan (stereo ? "BAL" : "PAN", prefix (ch) + (stereo ? "balance" : "panoramique"), ValueControl::pan(), colour::knobPan),
      peak ("PEAK", colour::ledRed),
      fader (prefix (ch) + "fader")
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
    bind (fx, [i] (auto& s) -> auto& { return s.channels[i].fxDb[0]; });
    addAndMakeVisible (peak);
    addAndMakeVisible (meter);

    title.setTooltip (utf8 ("Nom et entrée de la voie"));
    title.setColour (juce::TextButton::buttonColourId, colour::section);
    title.onClick = [this] { showChannelMenu(); };
    addAndMakeVisible (title);
    inserts.setTooltip (prefix (ch) + utf8 ("effets en insert"));
    inserts.setColour (juce::TextButton::buttonOnColourId, colour::knobFx);
    inserts.onClick = [this] { showInsertMenu(); };
    addAndMakeVisible (inserts);
}

void ChannelStrip::refresh()
{
    BoundPanel::refresh();
    const auto& state = console.state().channels[(size_t) channel];

    const auto name = state.name.empty() ? juce::String (spec::kChannelNames[(size_t) channel]) : utf8 (state.name);
    if (title.getButtonText() != name)
        title.setButtonText (name);
    title.setAlpha (layout().hasStrip (state.strip) ? 1.0f : 0.5f);
    inserts.setToggleState (! state.preFaderInsert.slots.empty() || ! state.postFaderInsert.slots.empty(), juce::dontSendNotification);
    const float level = console.engine().readChannelPeak (channel);
    meter.push (level);
    const auto now = juce::Time::getMillisecondCounter();
    if (level > dbToGain (spec::kPeakLedDb))
        peakSince = now;
    peak.setOn (peakSince != 0 && now - peakSince < 300);
}

void ChannelStrip::resized()
{
    auto area = getLocalBounds().reduced (3, 4);
    title.setBounds (area.removeFromTop (22));
    area.removeFromTop (3);

    const auto pair = [&area] (juce::Component& a, juce::Component* b, int height)
    {
        auto row = area.removeFromTop (height);
        if (b != nullptr)
            b->setBounds (row.removeFromRight (row.getWidth() / 2).reduced (1));
        a.setBounds (row.reduced (1));
    };
    if (stereo)
        pair (usb, nullptr, 19);
    else
        pair (pad, &lowCut, 19);

    constexpr int kKnobHeight = 54;
    gain.setBounds (area.removeFromTop (kKnobHeight));
    for (auto* k : { &high, &mid, &low })
        k->setBounds (area.removeFromTop (kKnobHeight));
    aux.setBounds (area.removeFromTop (kKnobHeight));
    pre.setBounds (area.removeFromTop (17).withSizeKeepingCentre (38, 16));
    fx.setBounds (area.removeFromTop (kKnobHeight));
    pan.setBounds (area.removeFromTop (kKnobHeight));
    area.removeFromTop (3);
    pair (mute, &solo, 20);
    pair (pfl, &inserts, 20);
    peak.setBounds (area.removeFromTop (14).withTrimmedLeft (14));
    area.removeFromTop (2);
    meter.setBounds (area.removeFromRight (11).reduced (0, 6));
    fader.setBounds (area);
}

void ChannelStrip::paint (juce::Graphics& g)
{
    g.setColour (channel % 2 == 0 ? colour::strip : colour::stripAlt);
    g.fillRect (getLocalBounds());
    g.setColour (colour::line);
    g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());
    for (const LabelledKnob* k : std::initializer_list<const LabelledKnob*> { &gain, &low, &fx }) // séparations de sections
        g.drawHorizontalLine (k->getBottom(), 6.0f, (float) (kWidth - 6));
}

namespace
{
// `field` renvoie le numéro de strip de la voie ou du retour USB. Un strip n'alimente qu'une colonne :
// choisir une entrée déjà prise échange les deux.
template <typename Field> juce::PopupMenu inputMenu (ConsoleController& console, Field field)
{
    const auto& state = console.state();
    const auto& status = console.status();
    juce::PopupMenu menu;
    for (int strip = kUnassigned; strip < kNumStrips; ++strip)
    {
        const bool available = strip == kUnassigned || status.layout.hasStrip (strip);
        auto text = stripName (strip);
        if (! available)
            text << utf8 (" — absente de ") << utf8 (status.engineName);
        else if (strip != kUnassigned && strip == state.usbReturn.strip)
            text << utf8 (" — retour USB");
        menu.addItem (text, available, field (state) == strip, [&console, field, strip]
        {
            console.edit ([&] (ConsoleState& s)
            {
                int& mine = field (s);
                const auto exchange = [&] (int& other)
                {
                    if (&other != &mine && strip != kUnassigned && other == strip)
                        other = mine;
                };
                for (auto& c : s.channels)
                    exchange (c.strip);
                exchange (s.usbReturn.strip);
                mine = strip;
            });
        });
    }
    return menu;
}
} // namespace

juce::PopupMenu usbInputMenu (ConsoleController& console)
{
    return inputMenu (console, [] (auto& s) -> auto& { return s.usbReturn.strip; });
}

juce::PopupMenu channelInputMenu (ConsoleController& console, int channel)
{
    const auto& ch = console.state().channels[(size_t) channel];
    auto menu = inputMenu (console, [i = (size_t) channel] (auto& s) -> auto& { return s.channels[i].strip; });
    if (! spec::isStereoChannel (channel))
    {
        menu.addSeparator();
        for (const auto& [value, text] : { std::pair { MonoSource::left, "Canal gauche" }, { MonoSource::right, "Canal droit" }, { MonoSource::sum, "Gauche + droite" } })
            menu.addItem (text, true, ch.monoSource == value, [&console, channel, v = value] { console.edit ([&] (ConsoleState& s) { s.channels[(size_t) channel].monoSource = v; }); });
    }
    return menu;
}

void ChannelStrip::showChannelMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("Voie " + juce::String (spec::kChannelNames[(size_t) channel]));
    menu.addItem ("Renommer...", [this] { rename(); });
    menu.addSubMenu (utf8 ("Entrée"), channelInputMenu (console, channel));
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (title));
}

void ChannelStrip::rename()
{
    auto* window = new juce::AlertWindow ("Renommer la voie", {}, juce::MessageBoxIconType::NoIcon, this);
    window->addTextEditor ("name", utf8 (console.state().channels[(size_t) channel].name));
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Annuler", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([this, window, safe = SafePointer (this)] (int result)
    {
        if (safe != nullptr && result == 1)
            console.edit ([&] (ConsoleState& s) { s.channels[(size_t) channel].name = window->getTextEditorContents ("name").trim().toStdString(); });
    }), true);
}

void ChannelStrip::showInsertMenu()
{
    const auto& ch = console.state().channels[(size_t) channel];
    const auto count = [] (const RackState& r) { return r.slots.empty() ? juce::String() : " (" + juce::String (r.slots.size()) + ")"; };
    juce::PopupMenu menu;
    menu.addItem (utf8 ("Insert pré-fader") + count (ch.preFaderInsert), [this] { if (onOpenRack) onOpenRack ({ RackId::Kind::channelPre, channel }); });
    menu.addItem (utf8 ("Insert post-fader") + count (ch.postFaderInsert), [this] { if (onOpenRack) onOpenRack ({ RackId::Kind::channelPost, channel }); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (inserts));
}
} // namespace c1202::ui
