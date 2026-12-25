#include "LatencyPanel.h"

namespace c1202::ui
{
namespace
{
constexpr std::array<int, 9> kBufferSizes { 128, 192, 256, 384, 512, 768, 1024, 1536, 2048 };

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

LatencyPanel::LatencyPanel (ConsoleController& c) : console (c)
{
    setUp (total, 20.0f, true, colour::silkscreen);
    setUp (breakdown, 13.0f, false, colour::dim);
    setUp (hiddenDelays, 12.0f, false, colour::ledYellow);
    setUp (hint, 13.0f, false, colour::silkscreen);
    hint.setJustificationType (juce::Justification::topLeft);
    hint.setMinimumHorizontalScale (1.0f); // à la ligne plutôt que resserré
    for (auto* child : std::initializer_list<juce::Component*> { &total, &breakdown, &hiddenDelays, &hint, &removeDelays, &exclusive })
        addAndMakeVisible (child);

    for (size_t b = 0; b < delays.size(); ++b)
    {
        const auto name = "Sortie " + juce::String (kBusNames[b]);
        delays[b] = std::make_unique<SendBar> (name + ", en ms", name + utf8 (" : délai ajouté"), delayRange(), colour::ledYellow);
        delays[b]->onEdit = [this, b] (float ms) { change ([=] (EngineTiming& t) { t.delayMs[b] = ms; }); };
        addAndMakeVisible (*delays[b]);
        setUp (notes[b], 12.0f, false, colour::dim);
        addAndMakeVisible (notes[b]);
    }
    removeDelays.setTooltip (utf8 ("Remet à zéro le délai de toutes les sorties, y compris celui que cache leur égaliseur"));
    removeDelays.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff8c2b25));
    removeDelays.onClick = [this] { change ([] (EngineTiming& t) { t.removeDelays(); }); };

    constexpr std::array<const char*, kPresets.size()> names { "RAPIDE", "ÉQUILIBRÉ", "SÛR" };
    for (size_t i = 0; i < presets.size(); ++i)
    {
        presets[i].setButtonText (utf8 (names[i]) + "  " + juce::String (kPresets[i]));
        presets[i].setTooltip (utf8 ("Règle d'un coup WDM et KS sur ") + juce::String (kPresets[i]) + utf8 (" échantillons, et MME sur le double"));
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
        addAndMakeVisible (driverLabels[d]);
    }
    exclusive.onClick = [this] { change ([on = exclusive.getToggleState()] (EngineTiming& t) { t.exclusiveInput = on; }); };

    setSize (660, 560);
    refresh();
    startTimerHz (5);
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
    const auto& status = console.status();
    const auto now     = console.outputDelay();
    if (std::exchange (adjustable, timing.has_value()) != timing.has_value())
        resized();
    for (auto* child : getChildren())
        if (child != &total && child != &breakdown && child != &hint)
            child->setVisible (adjustable);

    const auto say = [] (juce::Label& label, const juce::String& text) { label.setText (text, juce::dontSendNotification); };
    if (! status.isConnected())
    {
        say (total, "En attente du moteur audio");
        say (breakdown, utf8 (status.message));
        say (hint, {});
        return repaint();
    }
    total.setColour (juce::Label::textColourId, delayColour (now.totalMs()));
    say (total, utf8 ("Retard ajouté : ") + formatMs (now.totalMs()));
    say (breakdown, utf8 ("délai ") + formatMs (now.addedMs) + "  +  tampon " + formatMs (now.blockMs) + "  +  effets " + formatMs (now.effectsMs));
    if (! adjustable)
    {
        say (hint, utf8 ("Ce moteur n'ajoute aucun délai : seul compte son tampon, fixé par le serveur audio.\n"
                         "Sous Linux, pour un tampon plus court : PIPEWIRE_LATENCY=128/48000 Console1202"));
        return repaint();
    }

    const auto& t = *timing;
    const double rate = status.sampleRate > 0.0 ? status.sampleRate : 48000.0;
    for (size_t b = 0; b < delays.size(); ++b)
    {
        const bool present = status.layout.buses[b];
        delays[b]->setEnabled (present);
        delays[b]->setAlpha (present ? 1.0f : 0.35f);
        delays[b]->setCurrent (t.delayMs[b]);
        say (notes[b], ! present ? "absente de " + utf8 (status.engineName).fromLastOccurrenceOf (" ", false, false)
                     : (int) b == console.state().master.mainBus ? juce::String ("L MIX R") : (int) b == console.state().master.monitorBus ? juce::String ("casque")
                     : (int) b == console.state().master.auxBus ? juce::String ("AUX") : juce::String());
    }
    juce::StringArray hidden;
    for (size_t b = 0; b < t.eqDelayMs.size(); ++b)
        if (t.eqDelayMs[b] > 0.0f)
            hidden.add (juce::String (kBusNames[b]) + " " + formatMs (t.eqDelayMs[b]));
    say (hiddenDelays, hidden.isEmpty() ? juce::String() : utf8 ("En plus, dans l'égaliseur de Voicemeeter : ") + hidden.joinIntoString (", "));
    removeDelays.setEnabled (t.longestDelayMs() > 0.0f);

    for (size_t d = 0; d < buffers.size(); ++d)
    {
        fillBuffers (d, t.buffers[d], rate);
        const bool main = t.mainDriver == (AudioDriver) d;
        say (driverLabels[d], juce::String (kDriverNames[d]) + (main ? utf8 ("  ◂ A1") : juce::String()));
        driverLabels[d].setColour (juce::Label::textColourId, main ? colour::accent : colour::dim);
    }
    for (size_t i = 0; i < presets.size(); ++i)
    {
        auto same = t;
        same.setBuffers (kPresets[i]);
        presets[i].setToggleState (same == t, juce::dontSendNotification);
    }
    exclusive.setToggleState (t.exclusiveInput, juce::dontSendNotification);
    say (hint, advice (t, now));
    repaint();
}

juce::String LatencyPanel::advice (const EngineTiming& t, const ConsoleController::OutputDelay& now) const
{
    if (now.addedMs > 0.0)
        return utf8 ("Presque tout ce retard est un délai de synchronisation réglé sur la sortie. « Supprimer les délais » l'enlève aussitôt, sans couper le son.");
    if (t.longestDelayMs() > 0.0f)
        return utf8 ("La sortie principale est sans délai, mais une autre sortie est encore retardée.");
    if (t.mainDriver == AudioDriver::mme)
        return utf8 ("A1 passe par MME, le pilote le plus lent. Dans Voicemeeter, choisissez pour A1 la même carte en « WDM » ou « KS ».");
    return (now.blockMs > 3.0 ? utf8 ("Aucun délai ajouté. Pour gagner encore, essayez un tampon plus court ; si le son craque, revenez d'un cran.\n\n")
                              : utf8 ("Aucun délai ajouté, et le tampon est au plus court.\n\n"))
         + utf8 ("Vous vous entendez encore en retard ? La cause est ailleurs : casque Bluetooth, « Écouter ce périphérique » activé dans Windows, "
                 "ou retour audio d'OBS ou de Discord.");
}

void LatencyPanel::resized()
{
    auto area = getLocalBounds().reduced (20, 14);
    auto top  = area.removeFromTop (28);
    removeDelays.setBounds (top.removeFromRight (190));
    total.setBounds (top);
    breakdown.setBounds (area.removeFromTop (20));

    area.removeFromTop (14);
    delayTitle = area.removeFromTop (42);
    for (size_t b = 0; b < delays.size(); ++b)
    {
        auto row = area.removeFromTop (25).reduced (0, 2);
        notes[b].setBounds (row.removeFromRight (140).withTrimmedLeft (10));
        delays[b]->setBounds (row);
    }
    hiddenDelays.setBounds (area.removeFromTop (20));

    area.removeFromTop (8);
    bufferTitle = area.removeFromTop (42);
    auto row = area.removeFromTop (30);
    const int width = row.getWidth() / (int) presets.size();
    for (auto& p : presets)
        p.setBounds (row.removeFromLeft (width).reduced (2, 1));
    area.removeFromTop (8);
    for (size_t d = 0; d < buffers.size(); d += 2)
    {
        auto line = area.removeFromTop (30);
        for (size_t side = 0; side < 2; ++side)
        {
            auto half = side == 0 ? line.removeFromLeft (line.getWidth() / 2).withTrimmedRight (8) : line.withTrimmedLeft (8);
            driverLabels[d + side].setBounds (half.removeFromLeft (76));
            buffers[d + side].setBounds (half.reduced (0, 2));
        }
    }
    exclusive.setBounds (area.removeFromTop (28));
    area.removeFromTop (10);
    hint.setBounds (adjustable ? area : getLocalBounds().reduced (20, 90));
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
    section (delayTitle, "Délai de chaque sortie", "Un retard ajouté exprès, pour caler le son sur une image ou d'autres enceintes. Double-clic : zéro.");
    section (bufferTitle, "Tampons, par type de pilote", "Court : moins de retard. Long : moins de craquements. Un changement coupe le son un instant.");
}
} // namespace c1202::ui
