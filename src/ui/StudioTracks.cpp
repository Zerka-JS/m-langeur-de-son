#include "StudioTracks.h"

namespace c1202::ui
{
namespace
{
using Kind = RecordSource::Kind;

ValueControl::Range eqRange() { return ValueControl::linear (-spec::kEqRangeDb, spec::kEqRangeDb, 0.0f, "dB"); }

juce::String busName (const ConsoleController& console, int bus)
{
    const auto& m = console.state().master;
    return "Bus " + juce::String (kBusNames[(size_t) bus]) + (bus == m.mainBus ? "  (L MIX R)" : bus == m.monitorBus ? "  (casque)" : bus == m.auxBus ? "  (AUX)" : "");
}

void setText (juce::Button& b, const juce::String& text)
{
    if (b.getButtonText() != text)
        b.setButtonText (text);
}
} // namespace

juce::String recordSourceName (const ConsoleController& console, RecordSource s)
{
    switch (s.kind)
    {
        case Kind::none:    break;
        case Kind::input:   return utf8 ("Entrée ") + spec::kChannelNames[(size_t) s.index];
        case Kind::channel: return "Voie " + juce::String (spec::kChannelNames[(size_t) s.index]);
        case Kind::bus:     return s.index == console.state().master.mainBus ? juce::String ("L MIX R") : "Bus " + juce::String (kBusNames[(size_t) s.index]);
    }
    return utf8 ("Pas d'entrée");
}

juce::PopupMenu recordSourceMenu (const ConsoleController& console, RecordSource current, std::function<void (RecordSource)> choose)
{
    juce::PopupMenu menu;
    const auto add = [&] (const juce::String& text, RecordSource s) { menu.addItem (text, true, s == current, [choose, s] { choose (s); }); };
    const auto channelName = [&console] (int c)
    {
        return juce::String (spec::kChannelNames[(size_t) c]) + customName (console, c);
    };
    add (utf8 ("Rien (piste de lecture)"), {});
    menu.addSectionHeader (utf8 ("Voie, avec son gain, son égaliseur et ses VST"));
    for (int c = 0; c < spec::kNumChannels; ++c)
        add ("Voie " + channelName (c), { Kind::channel, c });
    menu.addSectionHeader (utf8 ("Entrée brute, sans aucun effet"));
    for (int c = 0; c < spec::kNumChannels; ++c)
        add (utf8 ("Entrée ") + channelName (c), { Kind::input, c });
    menu.addSectionHeader (utf8 ("Mélange de la console"));
    for (int b = 0; b < kNumBuses; ++b)
        add (busName (console, b), { Kind::bus, b });
    return menu;
}

// --- Base -----------------------------------------------------------------------------------
bool TrackList::tracksChanged()
{
    const auto& tracks = studio.project().tracks;
    if (std::equal (tracks.begin(), tracks.end(), ids.begin(), ids.end(), [] (const auto& t, auto id) { return t.id == id; }))
        return false;
    ids.clear();
    for (const auto& t : tracks)
        ids.push_back (t.id);
    return true;
}

void TrackList::rename (std::uint64_t track, const juce::String& name)
{
    if (const auto text = name.trim().toStdString(); ! text.empty())
        edit (track, "Renommer la piste", [&] (StudioTrack& t) { t.name = text; });
}

void TrackList::showTrackMenu (std::uint64_t id, juce::Component& from)
{
    const auto& p = studio.project();
    const auto* track = p.track (id);
    if (track == nullptr)
        return;
    const int rank = (int) (track - p.tracks.data()), count = (int) p.tracks.size();
    juce::PopupMenu colours;
    for (int c = 0; c < 12; ++c)
    {
        juce::PopupMenu::Item item ("Couleur " + juce::String (c + 1));
        item.setColour (trackColour (c)).setTicked (track->colour % 12 == c).setAction ([this, id, c] { edit (id, "Couleur", [c] (StudioTrack& t) { t.colour = c; }); });
        colours.addItem (item);
    }
    juce::PopupMenu menu;
    menu.addSubMenu ("Couleur", colours);
    menu.addItem (utf8 ("Dupliquer la piste"), count < kMaxStudioTracks, false, [this, id, rank]
    {
        studio.edit ("Dupliquer la piste", [&] (StudioProject& s)
        {
            const auto source = *s.track (id); // copie : la liste va bouger
            auto* fresh = s.addTrack (source.name);
            if (fresh == nullptr)
                return;
            const auto newId = fresh->id;
            const int slot   = fresh->slot;
            *fresh = source;
            fresh->id     = newId;
            fresh->slot   = slot;
            fresh->armed  = false;
            fresh->clips.clear();
            for (const auto& c : source.clips)
                s.addClip (newId, c);
            s.moveTrack (newId, rank + 1);
        });
    });
    menu.addItem ("Monter", rank > 0, false, [this, id, rank] { studio.edit ("Déplacer la piste", [&] (StudioProject& s) { s.moveTrack (id, rank - 1); }); });
    menu.addItem ("Descendre", rank + 1 < count, false, [this, id, rank] { studio.edit ("Déplacer la piste", [&] (StudioProject& s) { s.moveTrack (id, rank + 1); }); });
    menu.addSeparator();
    if (! track->volumeCurve.empty())
        menu.addItem ("Effacer l'automation", [this, id] { edit (id, "Automation", [] (StudioTrack& t) { t.volumeCurve.clear(); }); });
    menu.addItem ("Supprimer la piste", [this, id] { studio.edit ("Supprimer la piste", [id] (StudioProject& s) { s.removeTrack (id); }); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (from));
}

// --- Tête de piste --------------------------------------------------------------------------
class TrackHeaders::Header final : public juce::Component
{
public:
    Header (TrackHeaders& o, std::uint64_t track)
        : owner (o), id (track),
          mute ("M", "Couper la piste", colour::ledRed), solo ("S", "Solo : seules les pistes en solo s'entendent", colour::ledYellow),
          arm ("R", utf8 ("Armer : la piste enregistrera son entrée"), colour::ledRed), curve ("AUTO", "Montrer la courbe de volume", colour::accent),
          volume ("VOL", "Volume de la piste", ValueControl::fader(), colour::accent)
    {
        name.setFont (font (13.5f, true));
        name.setEditable (false, true);
        name.setTooltip ("Double-clic : renommer. Clic droit : menu de la piste.");
        name.setMinimumHorizontalScale (0.75f);
        name.setBorderSize ({ 0, 2, 0, 2 });
        name.addMouseListener (this, false);
        name.onTextChange = [this] { owner.rename (id, name.getText()); };
        mute.onEdit   = [this] (bool on) { owner.edit (id, "Muet", [on] (StudioTrack& t) { t.mute = on; }); };
        solo.onEdit   = [this] (bool on) { owner.edit (id, "Solo", [on] (StudioTrack& t) { t.solo = on; }); };
        arm.onEdit    = [this] (bool on) { setArmed (on); };
        curve.onEdit  = [this] (bool on) { owner.studio.adjust ([&] (StudioProject& p) { if (auto* t = p.track (id)) t->automationShown = on; }); };
        volume.onEdit = [this] (float db) { owner.edit (id, "Volume", [db] (StudioTrack& t) { t.volumeDb = db; }, true); };
        for (auto* b : { &input, &output })
            b->setColour (juce::TextButton::buttonColourId, colour::section);
        input.setTooltip (utf8 ("Ce que la piste enregistre"));
        output.setTooltip (utf8 ("Voie du mélangeur où la piste arrive : ses VST, son fader et ses sorties s'y appliquent"));
        input.onClick = [this] { chooseInput (false); };
        output.onClick = [this]
        {
            if (const auto* t = owner.studio.project().track (id))
                destinationMenu (owner.console, t->output, [this] (int to) { owner.edit (id, "Sortie de la piste", [to] (StudioTrack& k) { k.output = to; }); })
                    .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (output));
        };
        for (auto* child : std::initializer_list<juce::Component*> { &name, &mute, &solo, &arm, &curve, &volume, &input, &output, &meter })
            addAndMakeVisible (child);
    }

    void refresh (StereoLevel level)
    {
        const auto* t = owner.studio.project().track (id);
        if (t == nullptr)
            return;
        if (! name.isBeingEdited())
            name.setText (utf8 (t->name), juce::dontSendNotification);
        mute.setCurrent (t->mute);
        solo.setCurrent (t->solo);
        arm.setCurrent (t->armed);
        curve.setCurrent (t->automationShown);
        volume.setCurrent (t->volumeDb);
        setText (input, recordSourceName (owner.console, t->input) + utf8 (" ▾"));
        setText (output, utf8 ("→ ") + destinationName (t->output) + utf8 (" ▾"));
        meter.push (level.left, level.right);
        const auto now = std::pair { trackColour (t->colour), owner.layout.track == id };
        if (now != look)
        {
            look = now;
            repaint();
        }
    }
    void resized() override
    {
        auto area = getLocalBounds().withHeight (StudioLayout::kTrackHeight).withTrimmedLeft (10).reduced (3, 4);
        meter.setBounds (area.removeFromRight (12));
        area.removeFromRight (4);
        const int row = area.getHeight() / 3;
        auto first = area.removeFromTop (row), second = area.removeFromTop (row);
        curve.setBounds (first.removeFromRight (42).reduced (1, 2));
        name.setBounds (first);
        for (auto* b : { &mute, &solo, &arm })
            b->setBounds (second.removeFromLeft (26).reduced (1, 2));
        volume.setBounds (second.reduced (3, 3));
        input.setBounds (area.removeFromLeft (area.getWidth() / 2).reduced (1, 2));
        output.setBounds (area.reduced (1, 2));
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (look.second ? juce::Colour (0xff40454d) : colour::strip);
        g.setColour (look.first);
        g.fillRect (getLocalBounds().withTrimmedBottom (1).removeFromLeft (7));
        g.setColour (colour::groove);
        g.fillRect (getLocalBounds().removeFromBottom (1));
        if (getHeight() > StudioLayout::kTrackHeight)
        {
            g.setColour (colour::dim);
            g.setFont (font (11.0f));
            g.drawText ("Automation du volume", getLocalBounds().withTrimmedTop (StudioLayout::kTrackHeight).reduced (16, 6), juce::Justification::topLeft);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        owner.layout.track = id;
        ++owner.layout.version;
        if (e.mods.isPopupMenu())
            owner.showTrackMenu (id, name);
    }

private:
    void setArmed (bool on)
    {
        const auto* t = owner.studio.project().track (id);
        if (t == nullptr || owner.studio.isRecording())
            return;
        if (on && t->input.kind == RecordSource::Kind::none)
            return chooseInput (true); // armer sans entrée n'enregistrerait rien : on la demande
        owner.studio.adjust ([&] (StudioProject& p) { if (auto* k = p.track (id)) k->armed = on; });
    }
    void chooseInput (bool thenArm)
    {
        if (const auto* t = owner.studio.project().track (id); t != nullptr && ! owner.studio.isRecording())
            recordSourceMenu (owner.console, t->input, [this, thenArm] (RecordSource s)
            {
                owner.edit (id, "Entrée de la piste", [&] (StudioTrack& k)
                {
                    k.input = s;
                    k.armed = s.kind != RecordSource::Kind::none && (k.armed || thenArm);
                });
            }).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (input));
    }

    TrackHeaders& owner;
    const std::uint64_t id;
    juce::Label name;
    LedButton mute, solo, arm, curve;
    SendBar volume;
    juce::TextButton input, output;
    LedMeter meter { 2 };
    std::pair<juce::Colour, bool> look;
    friend class TrackHeaders;
};

TrackHeaders::TrackHeaders (ConsoleController& c, StudioController& s, StudioLayout& l) : TrackList (c, s, l) {}
TrackHeaders::~TrackHeaders() = default;

void TrackHeaders::refresh()
{
    if (tracksChanged())
    {
        headers.clear();
        for (const auto id : ids)
        {
            headers.push_back (std::make_unique<Header> (*this, id));
            addAndMakeVisible (*headers.back());
        }
        shownTop = -1;
    }
    if (const int height = StudioLayout::totalHeight (studio.project()); shownTop != layout.top || shownHeight != height)
    {
        shownTop    = layout.top;
        shownHeight = height;
        resized();
    }
    for (size_t i = 0; i < headers.size(); ++i)
        headers[i]->refresh (meterOf != nullptr ? meterOf (studio.project().tracks[i].slot) : StereoLevel {});
}

void TrackHeaders::resized()
{
    int y = -layout.top;
    for (size_t i = 0; i < std::min (headers.size(), studio.project().tracks.size()); ++i)
    {
        const int h = StudioLayout::heightOf (studio.project().tracks[i]);
        headers[i]->setBounds (0, y, getWidth(), h);
        y += h;
    }
}

void TrackHeaders::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff1e2124)); }

void TrackHeaders::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    layout.top = juce::jlimit (0, std::max (0, StudioLayout::totalHeight (studio.project()) - getHeight()), layout.top - juce::roundToInt (wheel.deltaY * 260.0f));
    ++layout.version;
}

// --- Mixage des pistes ----------------------------------------------------------------------
class TrackMixer::Strip final : public juce::Component
{
public:
    Strip (TrackMixer& o, std::uint64_t track)
        : owner (o), id (track),
          high ("AIGU", "Aigu 12 kHz", eqRange(), colour::knobEq), mid (utf8 ("MÉD"), utf8 ("Médium 1 kHz"), eqRange(), colour::knobEq), low ("GRAVE", "Grave 80 Hz", eqRange(), colour::knobEq),
          pan ("PAN", "Panoramique", ValueControl::pan(), colour::knobPan),
          mute ("M", "Couper la piste", colour::ledRed), solo ("S", "Solo", colour::ledYellow), fader ("Volume de la piste")
    {
        const auto knob = [this] (LabelledKnob& k, const char* what, float StudioTrack::* field)
        {
            k.knob.onEdit = [this, what, field] (float v) { owner.edit (id, what, [&] (StudioTrack& t) { t.*field = v; }, true); };
        };
        knob (high, "Égaliseur aigu", &StudioTrack::highDb);
        knob (mid, "Égaliseur médium", &StudioTrack::midDb);
        knob (low, "Égaliseur grave", &StudioTrack::lowDb);
        knob (pan, "Panoramique", &StudioTrack::pan);
        mute.onEdit  = [this] (bool on) { owner.edit (id, "Muet", [on] (StudioTrack& t) { t.mute = on; }); };
        solo.onEdit  = [this] (bool on) { owner.edit (id, "Solo", [on] (StudioTrack& t) { t.solo = on; }); };
        fader.onEdit = [this] (float db) { owner.edit (id, "Volume", [db] (StudioTrack& t) { t.volumeDb = db; }, true); };
        name.setFont (font (12.0f, true));
        name.setJustificationType (juce::Justification::centred);
        name.setColour (juce::Label::textColourId, juce::Colour (0xff14171a));
        name.setMinimumHorizontalScale (0.6f);
        name.setBorderSize ({ 0, 2, 0, 2 });
        name.setEditable (false, true);
        name.onTextChange = [this] { owner.rename (id, name.getText()); };
        name.addMouseListener (this, false);
        value.setFont (font (10.5f));
        value.setBorderSize ({});
        value.setJustificationType (juce::Justification::centred);
        value.setColour (juce::Label::backgroundColourId, colour::groove);
        value.setEditable (true);
        value.onTextChange = [this] { fader.setFromText (value.getText()); };
        for (auto* child : std::initializer_list<juce::Component*> { &high, &mid, &low, &pan, &mute, &solo, &fader, &meter, &name, &value })
            addAndMakeVisible (child);
    }
    void refresh (StereoLevel level)
    {
        const auto* t = owner.studio.project().track (id);
        if (t == nullptr)
            return;
        high.knob.setCurrent (t->highDb);
        mid.knob.setCurrent (t->midDb);
        low.knob.setCurrent (t->lowDb);
        pan.knob.setCurrent (t->pan);
        mute.setCurrent (t->mute);
        solo.setCurrent (t->solo);
        fader.setCurrent (t->volumeDb);
        if (! name.isBeingEdited())
            name.setText (utf8 (t->name), juce::dontSendNotification);
        if (! value.isBeingEdited())
            value.setText (fader.getTextFromValue (fader.getValue()).upToFirstOccurrenceOf (" dB", false, false), juce::dontSendNotification);
        meter.push (level.left, level.right);
        const auto now = std::pair { trackColour (t->colour), owner.layout.track == id };
        if (now != look)
        {
            look = now;
            repaint();
        }
    }
    void resized() override
    {
        auto area = getLocalBounds().withTrimmedTop (4).reduced (3, 0);
        name.setBounds (getLocalBounds().removeFromBottom (22));
        area.removeFromBottom (24);
        auto eq = area.removeFromTop (43);
        const int third = eq.getWidth() / 3;
        high.setBounds (eq.removeFromLeft (third));
        mid.setBounds (eq.removeFromLeft (third));
        low.setBounds (eq);
        auto line = area.removeFromTop (43);
        pan.setBounds (line.removeFromLeft (line.getWidth() / 2));
        mute.setBounds (line.removeFromTop (line.getHeight() / 2).reduced (2, 1));
        solo.setBounds (line.reduced (2, 1));
        value.setBounds (area.removeFromBottom (15));
        area.removeFromTop (2);
        meter.setBounds (area.removeFromRight (18).reduced (1, 0));
        fader.setBounds (area);
        meter.setTravel (fader.getPositionOfValue (1.0), fader.getPositionOfValue (0.0));
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (look.second ? juce::Colour (0xff40454d) : colour::strip);
        g.setColour (look.first);
        g.fillRect (getLocalBounds().removeFromTop (3));
        g.fillRect (name.getBounds());
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        owner.layout.track = id;
        ++owner.layout.version;
        if (e.mods.isPopupMenu())
            owner.showTrackMenu (id, name);
    }

private:
    TrackMixer& owner;
    const std::uint64_t id;
    LabelledKnob high, mid, low, pan;
    LedButton mute, solo;
    Fader fader;
    BarMeter meter { 2 };
    juce::Label name, value;
    std::pair<juce::Colour, bool> look;
};

TrackMixer::TrackMixer (ConsoleController& c, StudioController& s, StudioLayout& l) : TrackList (c, s, l)
{
    viewport.setViewedComponent (&row, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (9);
    addAndMakeVisible (viewport);
}

TrackMixer::~TrackMixer() = default;

void TrackMixer::readMeters()
{
    for (const auto& t : studio.project().tracks)
        levels[(size_t) t.slot] = studio.readTrackLevel (t.slot);
}

void TrackMixer::refresh()
{
    if (tracksChanged())
    {
        strips.clear();
        for (const auto id : ids)
        {
            strips.push_back (std::make_unique<Strip> (*this, id));
            row.addAndMakeVisible (*strips.back());
        }
        resized();
        repaint();
    }
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->refresh (level (studio.project().tracks[i].slot));
}

void TrackMixer::resized()
{
    constexpr int kStrip = 92;
    viewport.setBounds (getLocalBounds().withTrimmedTop (2));
    const int width  = (int) strips.size() * (kStrip + 2);
    const int height = viewport.getHeight() - (width > viewport.getWidth() ? viewport.getScrollBarThickness() : 0);
    row.setSize (std::max (1, width), height);
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setBounds ((int) i * (kStrip + 2), 0, kStrip, height);
}

void TrackMixer::paint (juce::Graphics& g)
{
    g.fillAll (colour::groove);
    if (strips.empty())
    {
        g.setColour (colour::dim);
        g.setFont (font (13.0f));
        g.drawText (utf8 ("Le mixage de vos pistes apparaîtra ici"), getLocalBounds(), juce::Justification::centred);
    }
}
} // namespace c1202::ui
