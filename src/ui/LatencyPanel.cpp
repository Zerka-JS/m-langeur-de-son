#include "LatencyPanel.h"

namespace c1202::ui
{
namespace
{
constexpr std::array<int, 9> kBufferSizes { 128, 192, 256, 384, 512, 768, 1024, 1536, 2048 };
constexpr int kDeviceRow = 28;

ValueControl::Range delayRange()
{
    auto r = ValueControl::linear (0.0f, EngineTiming::kMaxDelayMs, 0.0f, "ms", 0);
    r.fromPosition = [] (float p) { return std::round (EngineTiming::kMaxDelayMs * p); }; // à la milliseconde
    return r;
}

void setUp (juce::Label& label, float height, bool bold, juce::Colour c)
{
    label.setFont (font (height, bold));
    label.setColour (juce::Label::textColourId, c);
    label.setBorderSize ({});
    label.setMinimumHorizontalScale (0.85f);
}
} // namespace

juce::String formatMs (double ms) { return (ms >= 100.0 ? juce::String (juce::roundToInt (ms)) : juce::String (ms, 1)) + " ms"; }
juce::Colour delayColour (double ms) { return ms > 60.0 ? colour::ledRed : ms > 25.0 ? colour::ledYellow : colour::ledGreen; }

LatencyPanel::LatencyPanel (ConsoleController& c, std::function<void()> driverChanged) : console (c), onDriverChanged (std::move (driverChanged))
{
    setUp (total, 20.0f, true, colour::silkscreen);
    setUp (breakdown, 13.0f, false, colour::dim);
    setUp (hiddenDelays, 12.0f, false, colour::ledYellow);
    setUp (hint, 13.0f, false, colour::silkscreen);
    hint.setJustificationType (juce::Justification::topLeft);
    hint.setMinimumHorizontalScale (1.0f); // à la ligne plutôt que resserré
    for (auto* child : std::initializer_list<juce::Component*> { &total, &breakdown, &hiddenDelays, &hint, &minimise, &removeDelays, &swift, &exclusive })
        addAndMakeVisible (child);
    minimise.setTooltip (utf8 ("D'un coup : aucun délai, tampons au plus court, micros et sorties par WDM plutôt que MME"));
    minimise.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2f7d43));
    minimise.onClick = [this]
    {
        console.minimiseDelay();
        onDriverChanged();
        refresh();
    };
    removeDelays.setTooltip (utf8 ("Remet à zéro le délai de toutes les sorties, y compris celui que cache leur égaliseur"));
    removeDelays.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff8c2b25));
    removeDelays.onClick = [this] { change ([] (EngineTiming& t) { t.removeDelays(); }); };

    const auto addDevice = [this] (Device& row, bool isInput, size_t index, const juce::String& name)
    {
        setUp (row.name, 14.0f, true, colour::silkscreen);
        row.name.setText (name, juce::dontSendNotification);
        setUp (row.card, 13.0f, false, colour::dim);
        row.driver.setTitle (name + ", pilote");
        row.driver.setTooltip (utf8 ("Par quel pilote Voicemeeter atteint cette carte. MME est le plus lent ; WDM et KS sont rapides."));
        row.driver.setTextWhenNothingSelected (utf8 ("pilote ?"));
        row.driver.onChange = [this, &row, isInput, index]
        {
            console.backend().selectDriver (isInput, (int) index, (AudioDriver) (row.driver.getSelectedId() - 1));
            onDriverChanged();
            refresh();
        };
        for (auto* child : std::initializer_list<juce::Component*> { &row.name, &row.card, &row.driver })
            addAndMakeVisible (child);
    };
    for (size_t b = 0; b < outputs.size(); ++b)
    {
        auto& row = outputs[b];
        addDevice (row, false, b, kBusNames[b]);
        row.delay = std::make_unique<SendBar> (utf8 ("Délai, en ms"), "Sortie " + juce::String (kBusNames[b]) + utf8 (" : délai ajouté"), delayRange(), colour::ledYellow);
        row.delay->onEdit = [this, b] (float ms) { change ([=] (EngineTiming& t) { t.delayMs[b] = ms; }); };
        setUp (row.total, 14.0f, true, colour::silkscreen);
        row.total.setJustificationType (juce::Justification::centredRight);
        row.total.setTooltip (utf8 ("Du micro à cette sortie"));
        addAndMakeVisible (*row.delay);
        addAndMakeVisible (row.total);
    }
    for (size_t i = 0; i < inputs.size(); ++i)
        addDevice (inputs[i], true, i, utf8 ("Entrée ") + juce::String ((int) i + 1));

    constexpr std::array<const char*, kPresets.size()> names { "RAPIDE", "ÉQUILIBRÉ", "SÛR" };
    for (size_t i = 0; i < presets.size(); ++i)
    {
        presets[i].setButtonText (utf8 (names[i]) + "  " + juce::String (kPresets[i]));
        presets[i].setTooltip (utf8 ("Règle d'un coup WDM et KS sur ") + juce::String (kPresets[i]) + utf8 (" échantillons, et MME sur le double, 512 au moins"));
        presets[i].setColour (juce::TextButton::buttonOnColourId, colour::accent);
        presets[i].onClick = [this, i] { change ([i] (EngineTiming& t) { t.setBuffers (kPresets[i]); }); };
        addAndMakeVisible (presets[i]);
    }
    for (size_t d = 0; d < buffers.size(); ++d)
    {
        buffers[d].setTitle ("Tampon " + juce::String (kDriverNames[d]));
        buffers[d].onChange = [this, d] { change ([this, d] (EngineTiming& t) { t.buffers[d] = buffers[d].getSelectedId() - 1; }); };
        addAndMakeVisible (buffers[d]);
        setUp (driverLabels[d], 13.0f, true, colour::dim);
        driverLabels[d].setText (kDriverNames[d], juce::dontSendNotification);
        addAndMakeVisible (driverLabels[d]);
    }
    swift.onClick     = [this] { change ([on = swift.getToggleState()] (EngineTiming& t) { t.swiftInput = on; }); };
    exclusive.onClick = [this] { change ([on = exclusive.getToggleState()] (EngineTiming& t) { t.exclusiveInput = on; }); };

    refresh();
    setSize (720, preferredHeight());
    startTimerHz (5);
}

void LatencyPanel::fillDevice (Device& row, const DevicePath& path)
{
    for (auto* child : std::initializer_list<juce::Component*> { &row.name, &row.card, &row.driver })
        child->setVisible (row.shown);
    row.card.setText (path.name.empty() ? utf8 ("aucun périphérique") : utf8 (path.name), juce::dontSendNotification);
    if (path.name.empty())
        return row.driver.setVisible (false);
    if (row.driver.isPopupActive())
        return;
    // Le numéro d'une ligne est son pilote, plus un : JUCE réserve le zéro.
    std::vector<int> ids;
    for (size_t d = 0; d < kDriverNames.size(); ++d)
        if (! path.choices[d].empty() || path.driver == (AudioDriver) d)
            ids.push_back ((int) d + 1);
    bool same = row.driver.getNumItems() == (int) ids.size();
    for (int i = 0; same && i < (int) ids.size(); ++i)
        same = row.driver.getItemId (i) == ids[(size_t) i];
    if (! same)
    {
        row.driver.clear (juce::dontSendNotification);
        for (const int id : ids)
            row.driver.addItem (kDriverNames[(size_t) id - 1], id);
    }
    row.driver.setSelectedId (path.driver ? (int) *path.driver + 1 : 0, juce::dontSendNotification);
    row.driver.setEnabled (ids.size() > (path.driver ? 1u : 0u));
    row.driver.setColour (juce::ComboBox::textColourId, path.driver == AudioDriver::mme ? colour::ledYellow : colour::silkscreen);
}

void LatencyPanel::fillBuffers (size_t driver, int current, double sampleRate)
{
    auto& box = buffers[driver];
    if (box.isPopupActive())
        return;
    // Le numéro d'une ligne est sa taille, plus un : JUCE réserve le zéro.
    std::vector<int> sizes (kBufferSizes.begin(), kBufferSizes.end());
    if (driver == (size_t) AudioDriver::asio)
        sizes.insert (sizes.begin(), 0);
    if (current != EngineTiming::kUnknownBuffer && std::find (sizes.begin(), sizes.end(), current) == sizes.end())
        sizes.push_back (current);
    const auto text = [&] (int size) { return size == 0 ? utf8 ("choisi par le pilote ASIO") : juce::String (size) + utf8 (" échantillons   ") + formatMs (1000.0 * size / sampleRate); };
    if (box.getNumItems() != (int) sizes.size() || box.getItemText (box.getNumItems() - 1) != text (sizes.back()))
    {
        box.clear (juce::dontSendNotification);
        for (const int size : sizes)
            box.addItem (text (size), size + 1);
    }
    box.setEnabled (current != EngineTiming::kUnknownBuffer);
    box.setSelectedId (current == EngineTiming::kUnknownBuffer ? 0 : current + 1, juce::dontSendNotification);
}

void LatencyPanel::refresh()
{
    const auto timing  = console.backend().timing();
    const auto used    = console.backend().devicesInUse();
    const auto& status = console.status();
    const auto say     = [] (juce::Label& label, const juce::String& text) { label.setText (text, juce::dontSendNotification); };

    bool changed = std::exchange (adjustable, timing.has_value()) != timing.has_value();
    const auto show = [&changed] (Device& row, bool wanted) { changed = std::exchange (row.shown, wanted) != wanted || changed; };
    for (size_t b = 0; b < outputs.size(); ++b)
        show (outputs[b], adjustable && status.layout.buses[b]);
    for (size_t i = 0; i < inputs.size(); ++i)
        show (inputs[i], adjustable && ! used.inputs[i].name.empty());
    for (auto* child : getChildren())
        if (child != &total && child != &breakdown && child != &hint)
            child->setVisible (adjustable);
    for (size_t i = 0; i < inputs.size(); ++i)
        fillDevice (inputs[i], used.inputs[i]);

    // La sortie la plus lente, parmi celles qui servent.
    int slowest = kUnassigned;
    for (size_t b = 0; b < outputs.size(); ++b)
    {
        auto& row = outputs[b];
        fillDevice (row, used.outputs[b]);
        const bool inUse = row.shown && ! used.outputs[b].name.empty();
        const auto ms    = console.voiceDelay ((int) b).totalMs();
        row.delay->setVisible (row.shown);
        row.total.setVisible (inUse);
        row.total.setColour (juce::Label::textColourId, delayColour (ms));
        say (row.total, formatMs (ms));
        if (timing)
            row.delay->setCurrent (timing->delayMs[b]);
        if (inUse && (slowest == kUnassigned || ms > console.voiceDelay (slowest).totalMs()))
            slowest = (int) b;
    }
    if (changed)
    {
        if (const int height = preferredHeight(); getHeight() > 0 && height != getHeight())
            setSize (getWidth(), height);
        resized();
    }

    if (! status.isConnected())
    {
        say (total, "En attente du moteur audio");
        say (breakdown, utf8 (status.message));
        say (hint, {});
        return repaint();
    }
    const int heard = slowest != kUnassigned ? slowest : console.state().master.mainBus;
    const auto now  = console.voiceDelay (heard);
    total.setColour (juce::Label::textColourId, delayColour (now.totalMs()));
    say (total, utf8 ("Retour de votre voix : au moins ") + formatMs (now.totalMs()));
    say (breakdown, juce::String (kBusNames[(size_t) heard]) + utf8 (" :  délai ") + formatMs (now.addedMs) + "  +  micro " + formatMs (now.micMs) + "  +  sortie " + formatMs (now.outputMs) + "  +  effets " + formatMs (now.effectsMs));
    if (! adjustable)
    {
        say (hint, utf8 ("Ce moteur n'ajoute aucun délai : seul compte son tampon, fixé par le serveur audio.\n"
                         "Sous Linux, pour un tampon plus court : PIPEWIRE_LATENCY=128/48000 Console1202"));
        return repaint();
    }

    const auto& t = *timing;
    juce::StringArray hidden;
    for (size_t b = 0; b < t.eqDelayMs.size(); ++b)
        if (t.eqDelayMs[b] > 0.0f)
            hidden.add (juce::String (kBusNames[b]) + " " + formatMs (t.eqDelayMs[b]));
    say (hiddenDelays, hidden.isEmpty() ? juce::String() : utf8 ("En plus, dans l'égaliseur de Voicemeeter : ") + hidden.joinIntoString (", "));
    removeDelays.setEnabled (t.longestDelayMs() > 0.0f);

    for (size_t d = 0; d < buffers.size(); ++d)
    {
        fillBuffers (d, t.buffers[d], status.sampleRate > 0.0 ? status.sampleRate : 48000.0);
        const auto here   = [d] (const DevicePath& p) { return ! p.name.empty() && p.driver == (AudioDriver) d; };
        const bool inUse  = std::any_of (used.inputs.begin(), used.inputs.end(), here) || std::any_of (used.outputs.begin(), used.outputs.end(), here);
        driverLabels[d].setColour (juce::Label::textColourId, inUse ? colour::accent : colour::dim);
    }
    for (size_t i = 0; i < presets.size(); ++i)
    {
        auto same = t;
        same.setBuffers (kPresets[i]);
        presets[i].setToggleState (same == t, juce::dontSendNotification);
    }
    swift.setToggleState (t.swiftInput, juce::dontSendNotification);
    exclusive.setToggleState (t.exclusiveInput, juce::dontSendNotification);
    say (hint, advice (t, used, heard));
    repaint();
}

juce::String LatencyPanel::advice (const EngineTiming& t, const EngineDevices& used, int slowest) const
{
    if (t.longestDelayMs() > 0.0f)
        return utf8 ("Un délai est ajouté exprès sur une sortie. « Retard au minimum » l'enlève aussitôt.");
    const auto slow = [] (const DevicePath& p) { return p.canLeaveMme(); };
    if (std::any_of (used.inputs.begin(), used.inputs.end(), slow) || std::any_of (used.outputs.begin(), used.outputs.end(), slow))
        return utf8 ("Une carte passe par MME, le pilote le plus lent. « Retard au minimum » la fait passer par WDM.");
    const auto now = console.voiceDelay (slowest);
    if (now.effectsMs > 5.0)
        return utf8 ("Vos effets retardent la voix de ") + formatMs (now.effectsMs) + utf8 (". Dans « Rack détaillé », la latence de chacun est indiquée : écartez le plus lent de la voie du micro.");
    juce::String text;
    if (now.outputMs > 3.0 || now.micMs > 3.0)
        text = utf8 ("Pour gagner encore, essayez RAPIDE et le mode swift. Si le son craque, revenez d'un cran.");
    else
        text = utf8 ("Tout est au plus court. Si le son craque : décochez swift, puis passez sur ÉQUILIBRÉ.");
    const int phones = console.state().master.monitorBus;
    if (phones != A1 && phones != kUnassigned && phones < kNumHardwareBuses)
        text << utf8 (" Branchez le casque sur A1 : c'est la sortie qui donne le rythme aux autres, donc la plus directe.");
    return text + utf8 ("\nVous vous entendez encore en retard ? La cause est ailleurs : casque Bluetooth, « Écouter ce périphérique » activé dans Windows, "
                        "ou retour audio d'OBS ou de Discord. Si votre carte a son propre pilote ASIO, choisissez-le pour A1.");
}

int LatencyPanel::preferredHeight() const
{
    const auto shown = [] (const auto& rows) { return (int) std::count_if (rows.begin(), rows.end(), [] (const Device& r) { return r.shown; }); };
    return adjustable ? 510 + kDeviceRow * (shown (outputs) + std::max (1, shown (inputs))) : 220;
}

void LatencyPanel::resized()
{
    auto area = getLocalBounds().reduced (20, 14);
    auto top  = area.removeFromTop (48);
    minimise.setBounds (top.removeFromRight (190).withSizeKeepingCentre (190, 38));
    total.setBounds (top.removeFromTop (28));
    breakdown.setBounds (top);
    if (! adjustable)
        return hint.setBounds (area.withTrimmedTop (12));

    const auto place = [] (Device& row, juce::Rectangle<int> line)
    {
        row.name.setBounds (line.removeFromLeft (64));
        row.driver.setBounds (line.removeFromRight (84).reduced (0, 2));
        line.removeFromRight (10);
        return line;
    };
    area.removeFromTop (12);
    outputTitle = area.removeFromTop (42);
    removeDelays.setBounds (outputTitle.removeFromRight (180).withSizeKeepingCentre (180, 26));
    for (auto& row : outputs)
        if (row.shown)
        {
            auto line = area.removeFromTop (kDeviceRow);
            row.total.setBounds (line.removeFromRight (68));
            line = place (row, line);
            row.delay->setBounds (line.removeFromRight (190).reduced (0, 2));
            row.card.setBounds (line.withTrimmedRight (10));
        }
    hiddenDelays.setBounds (area.removeFromTop (18));

    area.removeFromTop (6);
    inputTitle = area.removeFromTop (42);
    bool any = false;
    for (auto& row : inputs)
        if (row.shown)
        {
            auto line = area.removeFromTop (kDeviceRow);
            line.removeFromRight (68);
            row.card.setBounds (place (row, line));
            any = true;
        }
    if (! any)
        area.removeFromTop (kDeviceRow);

    area.removeFromTop (12);
    bufferTitle = area.removeFromTop (42);
    auto line = area.removeFromTop (30);
    const int width = line.getWidth() / (int) presets.size();
    for (auto& p : presets)
        p.setBounds (line.removeFromLeft (width).reduced (2, 1));
    area.removeFromTop (6);
    for (size_t d = 0; d < buffers.size(); d += 2)
    {
        line = area.removeFromTop (30);
        for (size_t side = 0; side < 2; ++side)
        {
            auto half = side == 0 ? line.removeFromLeft (line.getWidth() / 2).withTrimmedRight (8) : line.withTrimmedLeft (8);
            driverLabels[d + side].setBounds (half.removeFromLeft (54));
            buffers[d + side].setBounds (half.reduced (0, 2));
        }
    }
    swift.setBounds (area.removeFromTop (26));
    exclusive.setBounds (area.removeFromTop (26));
    area.removeFromTop (8);
    hint.setBounds (area);
}

void LatencyPanel::paint (juce::Graphics& g)
{
    g.fillAll (colour::chassis);
    if (! adjustable)
        return;
    const auto section = [&g] (juce::Rectangle<int> area, const char* title, const char* text)
    {
        g.setColour (colour::silkscreen);
        g.setFont (font (15.0f, true));
        g.drawText (utf8 (title), area.removeFromTop (22), juce::Justification::centredLeft);
        g.setColour (colour::dim);
        g.setFont (font (12.0f));
        g.drawText (utf8 (text), area.removeFromTop (17), juce::Justification::centredLeft, true);
    };
    section (outputTitle, "Vos sorties", "Le délai est un retard ajouté exprès : glissez pour le régler, double-clic pour zéro.");
    section (inputTitle, "Vos micros", std::any_of (inputs.begin(), inputs.end(), [] (const Device& r) { return r.shown; })
                                           ? "Un micro qui passe par MME arrive nettement en retard." : "Aucun micro n'est choisi dans Voicemeeter.");
    section (bufferTitle, "Tampons, par type de pilote", "Court : moins de retard. Long : moins de craquements. Un changement coupe le son un instant.");
}
} // namespace c1202::ui
