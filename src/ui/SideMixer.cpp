#include "SideMixer.h"

#include "MediaUi.h"

namespace c1202::ui
{
namespace
{
constexpr int kName = 24, kTag = 15, kButton = 19, kKnob = 43, kRoutes = 68, kValue = 15, kGap = 3, kMinFader = 120;
constexpr int kStripMin = 45, kStripMax = 74, kMasterWidth = 72, kHeader = 66;

// Partie commune aux voies et au master : potards tant que la hauteur le permet, boutons, fader, nom.
class SideColumn : public BoundPanel
{
public:
    void refresh() override
    {
        BoundPanel::refresh();
        if (! value.isBeingEdited())
            value.setText (fader.getTextFromValue (fader.getValue()).upToFirstOccurrenceOf (" dB", false, false), juce::dontSendNotification);
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced (2, 0).withTrimmedTop (3);
        name.setBounds (getLocalBounds().removeFromBottom (kName));
        area.removeFromBottom (kName + kGap);
        tag = area.removeFromTop (kTag);
        area.removeFromTop (kGap);

        int spare = area.getHeight() - (int) buttons.size() * (kButton + 1) - kValue - 2 * kGap - kMinFader;
        for (auto* k : knobs) // du plus utile au moins utile ; le fader garde toujours sa course
        {
            const bool fits = (spare -= kKnob) >= 0;
            k->setVisible (fits);
            if (fits)
                k->setBounds (area.removeFromTop (kKnob));
        }
        if (routes != nullptr)
        {
            const bool fits = (spare -= kRoutes + kGap) >= 0;
            routes->setVisible (fits);
            if (fits)
            {
                routes->setBounds (area.removeFromTop (kRoutes));
                area.removeFromTop (kGap);
            }
        }
        for (auto* b : buttons)
        {
            b->setBounds (area.removeFromTop (kButton));
            area.removeFromTop (1);
        }
        area.removeFromTop (kGap);
        value.setBounds (area.removeFromBottom (kValue));
        meter.setBounds (area.removeFromRight (std::max (10, getWidth() / 5)).reduced (1, 0));
        fader.setBounds (area);
        meter.setTravel (fader.getPositionOfValue (1.0), fader.getPositionOfValue (0.0));
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::strip);
        g.setColour (tint);
        g.fillRect (getLocalBounds().removeFromTop (3));
        g.fillRect (name.getBounds());
        float x = (float) tag.getX();
        const float w = tags.empty() ? 0.0f : (float) tag.getWidth() / (float) tags.size();
        for (const auto& [full, colour] : tags) // qui entre dans cette voie, en plus de son entrée
        {
            const auto box  = juce::Rectangle<float> (x, (float) tag.getY() + 1.0f, w, (float) tag.getHeight() - 2.0f).reduced (0.5f, 0.0f);
            const auto text = tags.size() == 1 ? full : full.fromLastOccurrenceOf (" ", false, false).substring (0, 1); // « A », « B », « S »
            g.setColour (colour);
            g.fillRoundedRectangle (box, 2.0f);
            g.setColour (juce::Colour (0xff101214));
            g.setFont (font (10.0f, true));
            g.drawFittedText (text, box.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            x += w;
        }
    }

protected:
    using Tags = std::vector<std::pair<juce::String, juce::Colour>>;

    SideColumn (ConsoleController& c, const juce::String& faderName, juce::Colour t, juce::Colour cap = juce::Colour (0xffd5d8dc))
        : BoundPanel (c), fader (faderName, cap), tint (t)
    {
        name.setFont (font (12.0f, true));
        name.setJustificationType (juce::Justification::centred);
        name.setColour (juce::Label::textColourId, juce::Colour (0xff14171a));
        name.setMinimumHorizontalScale (0.6f);
        name.setBorderSize ({ 0, 1, 0, 1 });
        value.setFont (font (10.5f));
        value.setBorderSize ({});
        value.setJustificationType (juce::Justification::centred);
        value.setColour (juce::Label::backgroundColourId, colour::groove);
        value.setEditable (true);
        value.onTextChange = [this] { fader.setFromText (value.getText()); };
        for (auto* child : std::initializer_list<juce::Component*> { &fader, &meter, &value, &name })
            addAndMakeVisible (child);
    }
    void setTags (Tags t)
    {
        if (t != tags)
        {
            tags = std::move (t);
            repaint();
        }
    }

    Fader fader;
    BarMeter meter { 2 };
    juce::Label value, name;
    std::vector<juce::Component*> knobs;
    std::vector<LedButton*> buttons;
    BoundPanel* routes = nullptr;
    const juce::Colour tint;

private:
    juce::Rectangle<int> tag;
    Tags tags;
};
} // namespace

// --- Voies et retour USB --------------------------------------------------------------------
class SideMixer::Strip final : public SideColumn
{
public:
    Strip (ConsoleController& c, StudioController& s, DjController& d, int destination)
        : SideColumn (c, destinationName (destination) + " fader", destination == kUsbDestination ? juce::Colour (0xff4db6a5) : channelTint (destination)),
          studio (s), dj (d), index (destination), usb (destination == kUsbDestination),
          mute ("MUTE", title() + "couper", colour::ledRed), solo ("SOLO", title() + "solo", colour::ledYellow),
          pfl ("PFL", title() + utf8 ("écoute avant fader dans le casque"), colour::ledGreen),
          gain ("GAIN", title() + "GAIN", ValueControl::linear (spec::kGainMinDb, spec::kGainMaxDb, spec::kGainDefaultDb, "dB"), colour::knobGain),
          high ("HIGH", title() + "HIGH 12 kHz", eqRange(), colour::knobEq), mid ("MID", title() + "MID 1 kHz", eqRange(), colour::knobEq),
          low ("LOW", title() + "LOW 80 Hz", eqRange(), colour::knobEq), pan ("PAN", title() + "panoramique", ValueControl::pan(), colour::knobPan)
    {
        if (usb)
        {
            bind (fader, [] (auto& state) -> auto& { return state.usbReturn.gainDb; });
            bind (mute, [] (auto& state) -> auto& { return state.usbReturn.mute; });
            buttons = { &mute };
            outputs = std::make_unique<RouteButtons<Routes>> (c, "Retour USB", Routes { index }, 2);
        }
        else
        {
            const auto i = (size_t) index;
            bind (fader, [i] (auto& state) -> auto& { return state.channels[i].faderDb; });
            bind (mute, [i] (auto& state) -> auto& { return state.channels[i].mute; });
            bind (solo, [i] (auto& state) -> auto& { return state.channels[i].solo; });
            bind (pfl, [i] (auto& state) -> auto& { return state.channels[i].pfl; });
            bind (gain, [i] (auto& state) -> auto& { return state.channels[i].gainDb; });
            bind (high, [i] (auto& state) -> auto& { return state.channels[i].eqHighDb; });
            if (! spec::isStereoChannel (index))
                bind (mid, [i] (auto& state) -> auto& { return state.channels[i].eqMidDb; });
            bind (low, [i] (auto& state) -> auto& { return state.channels[i].eqLowDb; });
            bind (pan, [i] (auto& state) -> auto& { return state.channels[i].pan; });
            knobs = { &gain, &high, &mid, &low, &pan };
            if (spec::isStereoChannel (index)) // pas de MID sur une voie stéréo : sa place reste vide
            {
                addChildComponent (blank);
                knobs[2] = &blank;
            }
            buttons = { &mute, &solo, &pfl };
            outputs = std::make_unique<RouteButtons<Routes>> (c, destinationName (index), Routes { index }, 2);
        }
        routes = outputs.get();
        addAndMakeVisible (*outputs);
    }

    void refresh() override
    {
        SideColumn::refresh();
        outputs->refresh();
        const auto& s     = console.state();
        const int strip   = usb ? s.usbReturn.strip : s.channels[(size_t) index].strip;
        const bool open   = strip != kUnassigned;
        const auto custom = usb ? std::string() : s.channels[(size_t) index].name;
        name.setText (usb ? juce::String ("USB") : custom.empty() ? juce::String (spec::kChannelNames[(size_t) index]) : utf8 (custom), juce::dontSendNotification);
        name.setAlpha (open ? 1.0f : 0.5f);
        const auto level = open ? console.levels().strips[(size_t) strip] : StereoLevel {};
        meter.push (level.left, level.right);

        Tags players;
        for (int d = 0; d < kNumDecks; ++d)
            if (dj.deck (d).isLoaded() && dj.deck (d).destination == index)
                players.push_back ({ d == 0 ? "DJ A" : "DJ B", deckColour (d) });
        if (const auto& tracks = studio.project().tracks; std::any_of (tracks.begin(), tracks.end(), [this] (const auto& t) { return t.output == index && ! t.clips.empty(); }))
            players.push_back ({ "STUDIO", colour::ledYellow });
        setTags (std::move (players));
    }

private:
    struct Routes
    {
        int destination;
        template <typename S> auto& operator() (S& s) const { return destination == kUsbDestination ? s.usbReturn.routes : s.channels[(size_t) destination].routes; }
    };
    juce::String title() const { return destinationName (index) + utf8 (" · "); }
    static ValueControl::Range eqRange() { return ValueControl::linear (-spec::kEqRangeDb, spec::kEqRangeDb, 0.0f, "dB"); }

    StudioController& studio;
    DjController& dj;
    const int index;
    const bool usb;
    LedButton mute, solo, pfl;
    LabelledKnob gain, high, mid, low, pan;
    juce::Component blank;
    std::unique_ptr<RouteButtons<Routes>> outputs;
};

// --- Master ---------------------------------------------------------------------------------
class SideMixer::Master final : public SideColumn
{
public:
    explicit Master (ConsoleController& c)
        : SideColumn (c, "L MIX R fader", juce::Colour (0xffd9b44a), juce::Colour (0xffd64a3a)),
          phones ("CASQUE", "PHONES / CTRL ROOM", ValueControl::fader(), colour::accent), mute ("MUTE", "Couper L MIX R", colour::ledRed)
    {
        bind (fader, [] (auto& s) -> auto& { return s.buses[(size_t) s.master.mainBus].gainDb; });
        bind (mute, [] (auto& s) -> auto& { return s.buses[(size_t) s.master.mainBus].mute; });
        phones.knob.onEdit = [this] (float db) { console.edit ([&] (ConsoleState& s) { if (s.master.monitorBus != kUnassigned) s.buses[(size_t) s.master.monitorBus].gainDb = db; }); };
        follow ([this] (const ConsoleState& s)
        {
            phones.setEnabled (s.master.monitorBus != kUnassigned);
            if (s.master.monitorBus != kUnassigned)
                phones.knob.setCurrent (s.buses[(size_t) s.master.monitorBus].gainDb);
        });
        name.setText ("L MIX R", juce::dontSendNotification);
        addAndMakeVisible (phones);
        phones.addAndMakeVisible (phones.knob);
        knobs   = { &phones };
        buttons = { &mute };
    }
    void refresh() override
    {
        SideColumn::refresh();
        const auto& level = console.levels().buses[(size_t) console.state().master.mainBus];
        meter.push (level.left, level.right);
    }

private:
    LabelledKnob phones;
    LedButton mute;
};

// --- Ensemble -------------------------------------------------------------------------------
SideMixer::SideMixer (ConsoleController& c, StudioController& s, DjController& d)
    : console (c), studio (s), dj (d),
      panic ("COUPER TOUT", utf8 ("Urgence (F12) : coupe toutes les sorties de la console. Un second clic remet chaque sortie comme avant."), colour::ledRed),
      effectsOff ("SANS EFFETS", "Contourner tous les effets VST, dans toutes les voies", colour::ledYellow)
{
    for (int i = 0; i < kNumDestinations; ++i)
    {
        strips.push_back (std::make_unique<Strip> (c, s, d, i));
        row.addAndMakeVisible (*strips.back());
    }
    master = std::make_unique<Master> (c);
    viewport.setViewedComponent (&row, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (9);
    panic.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff8c2b25));
    panic.onEdit       = [this] (bool on) { console.setPanic (on); };
    effectsOff.onEdit  = [this] (bool on) { console.edit ([on] (ConsoleState& state) { state.rackBypass = on; }); };
    stopPlayers.setButtonText ("STOP LECTURE");
    stopPlayers.setTooltip (utf8 ("Arrête les deux platines et le studio. Vos micros et instruments restent ouverts."));
    stopPlayers.onClick = [this]
    {
        dj.stopAll();
        studio.stop();
    };
    for (auto* child : std::initializer_list<juce::Component*> { &viewport, master.get(), &panic, &effectsOff, &stopPlayers })
        addAndMakeVisible (child);
}

SideMixer::~SideMixer() = default;

void SideMixer::refresh()
{
    for (auto& s : strips)
        s->refresh();
    master->refresh();
    panic.setCurrent (console.isPanic());
    if (const auto text = console.isPanic() ? utf8 ("SON COUPÉ — REMETTRE") : juce::String ("COUPER TOUT"); panic.getButtonText() != text)
        panic.setButtonText (text);
    panic.setAlpha (console.isPanic() && juce::Time::getMillisecondCounter() % 1000 > 600 ? 0.6f : 1.0f); // clignote : on ne l'oublie pas
    effectsOff.setCurrent (console.state().rackBypass);
    stopPlayers.setEnabled (dj.isPlaying() || studio.isPlaying());
}

void SideMixer::resized()
{
    auto area   = getLocalBounds().withTrimmedLeft (3);
    auto header = area.removeFromTop (kHeader).reduced (3);
    panic.setBounds (header.removeFromTop (34).reduced (1));
    stopPlayers.setBounds (header.removeFromLeft (header.getWidth() / 2).reduced (1));
    effectsOff.setBounds (header.reduced (1));

    const int count = (int) strips.size(), room = area.getWidth() - kMasterWidth - 3;
    const bool scrolls = room < count * kStripMin;
    const auto bar     = area.removeFromBottom (scrolls ? viewport.getScrollBarThickness() : 0);
    master->setBounds (area.removeFromRight (kMasterWidth));
    area.removeFromRight (3);
    viewport.setBounds (area.withBottom (area.getBottom() + bar.getHeight()));
    // Trop étroit : une voie dépasse à moitié, pour qu'on voie que la rangée défile.
    const float width = scrolls ? (float) std::max (kStripMin, juce::roundToInt ((float) room / (std::floor ((float) room / (float) kStripMin - 0.5f) + 0.5f)))
                                : std::min ((float) kStripMax, (float) room / (float) count);
    row.setSize (juce::roundToInt (width * (float) count), area.getHeight());
    for (int i = 0; i < count; ++i)
    {
        const int x = juce::roundToInt (width * (float) i), next = juce::roundToInt (width * (float) (i + 1));
        strips[(size_t) i]->setBounds (x, 0, next - x - 1, area.getHeight());
    }
}

void SideMixer::paint (juce::Graphics& g)
{
    g.fillAll (colour::groove);
    g.setColour (console.isPanic() ? colour::ledRed : colour::accent);
    g.fillRect (getLocalBounds().removeFromLeft (2));
}
} // namespace c1202::ui
