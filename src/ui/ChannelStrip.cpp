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
      pan (stereo ? "BAL" : "PAN", prefix (ch) + (stereo ? "balance" : "panoramique"), ValueControl::pan(), colour::knobPan),
      peak ("PEAK", colour::ledRed),
      fader (prefix (ch) + "fader"),
      routes (c, "Voie " + juce::String (spec::kChannelNames[(size_t) ch]), Routes { (size_t) ch }, 1)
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
        const auto label = b == 0 ? juce::String ("FX") : "FX" + juce::String ((int) b + 1);
        fx[b] = std::make_unique<LabelledKnob> (label, prefix (ch) + utf8 ("départ ") + label, ValueControl::send(), colour::knobFx);
        bind (*fx[b], [i, b] (auto& s) -> auto& { return s.channels[i].fxDb[b]; });
        fx[b]->setVisible (b == 0);
    }
    addChildComponent (routes);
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

void ChannelStrip::setExtended (bool e)
{
    extended = e;
    routes.setVisible (e);
    for (size_t b = 1; b < fx.size(); ++b)
        fx[b]->setVisible (e);
    resized();
}

void ChannelStrip::refresh()
{
    BoundPanel::refresh();
    const auto& state = console.state().channels[(size_t) channel];

    const auto name = state.name.empty() ? juce::String (spec::kChannelNames[(size_t) channel]) : utf8 (state.name);
    if (title.getButtonText() != name)
        title.setButtonText (name);
    title.setAlpha (state.strip == kUnassigned && ! state.usbInput ? 0.5f : 1.0f);
    inserts.setToggleState (! state.preFaderInsert.slots.empty() || ! state.postFaderInsert.slots.empty(), juce::dontSendNotification);
    if (extended)
        routes.refresh();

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

    auto side = extended ? area.removeFromRight (kExtendedWidth - kCompactWidth) : juce::Rectangle<int>();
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
    side.removeFromTop (19 + kKnobHeight);
    for (auto* k : { &high, &mid, &low })
        k->setBounds (area.removeFromTop (kKnobHeight));
    aux.setBounds (area.removeFromTop (kKnobHeight));
    pre.setBounds (area.removeFromTop (17).withSizeKeepingCentre (38, 16));
    fx[0]->setBounds (area.removeFromTop (kKnobHeight));
    pan.setBounds (area.removeFromTop (kKnobHeight));
    area.removeFromTop (3);
    pair (mute, &solo, 20);
    pair (pfl, &inserts, 20);
    if (extended)
    {
        for (size_t b = 1; b < fx.size(); ++b)
            fx[b]->setBounds (side.removeFromTop (kKnobHeight));
        routes.setBounds (side.withTrimmedLeft (3).removeFromBottom (8 * 27)); // en face du fader
    }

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
    for (const LabelledKnob* k : std::initializer_list<const LabelledKnob*> { &gain, &low, fx[0].get() }) // séparations de sections
        g.drawHorizontalLine (k->getBottom(), 6.0f, (float) (kCompactWidth - 6));
}

void ChannelStrip::showChannelMenu()
{
    const auto& state = console.state();
    const auto& ch = state.channels[(size_t) channel];

    juce::PopupMenu inputs;
    for (int strip = kUnassigned; strip < kNumStrips; ++strip)
    {
        // Un strip n'alimente qu'une voie : choisir une entrée déjà prise échange les deux voies.
        const bool isUsb = strip != kUnassigned && strip == state.usbReturn.strip;
        inputs.addItem (stripName (strip) + (isUsb ? utf8 (" — retour USB") : juce::String()), ! isUsb, ch.strip == strip, [this, strip]
        {
            console.edit ([&] (ConsoleState& s)
            {
                auto& mine = s.channels[(size_t) channel];
                for (auto& other : s.channels)
                    if (&other != &mine && strip != kUnassigned && other.strip == strip)
                        other.strip = mine.strip;
                mine.strip = strip;
            });
        });
    }
    juce::PopupMenu menu;
    menu.addSectionHeader ("Voie " + juce::String (spec::kChannelNames[(size_t) channel]));
    menu.addItem ("Renommer...", [this] { rename(); });
    menu.addSubMenu (utf8 ("Entrée"), inputs);
    if (! stereo)
    {
        juce::PopupMenu source;
        for (const auto& [value, text] : { std::pair { MonoSource::left, "Canal gauche" }, { MonoSource::right, "Canal droit" }, { MonoSource::sum, "Gauche + droite" } })
            source.addItem (text, true, ch.monoSource == value, [this, v = value] { console.edit ([&] (ConsoleState& s) { s.channels[(size_t) channel].monoSource = v; }); });
        menu.addSubMenu ("Source mono", source);
    }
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
