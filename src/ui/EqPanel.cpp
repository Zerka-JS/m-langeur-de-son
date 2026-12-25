#include "EqPanel.h"

namespace c1202::ui
{
namespace
{
constexpr float kTopDb = 6.0f, kBottomDb = -18.0f, kLowHz = 20.0f, kHighHz = 20000.0f;

void setUp (juce::Label& label, float height, bool bold, juce::Colour c)
{
    label.setFont (font (height, bold));
    label.setColour (juce::Label::textColourId, c);
    label.setBorderSize ({});
    label.setMinimumHorizontalScale (0.85f);
}
} // namespace

// --- Courbe ---------------------------------------------------------------------------------
void EqPanel::Curve::set (const EqSettings& wanted)
{
    if (wanted == eq)
        return;
    eq = wanted;
    repaint();
}

void EqPanel::Curve::paint (juce::Graphics& g)
{
    const auto frame = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colour::groove);
    g.fillRoundedRectangle (frame, 4.0f);
    g.setColour (colour::line);
    g.drawRoundedRectangle (frame, 4.0f, 1.0f);

    const auto plot = frame.withTrimmedLeft (36.0f).withTrimmedRight (10.0f).withTrimmedTop (8.0f).withTrimmedBottom (20.0f);
    const auto xOf  = [&plot] (float hz) { return plot.getX() + plot.getWidth() * std::log (hz / kLowHz) / std::log (kHighHz / kLowHz); };
    const auto yOf  = [&plot] (float db) { return juce::jmap (juce::jlimit (kBottomDb, kTopDb, db), kTopDb, kBottomDb, plot.getY(), plot.getBottom()); };
    g.setFont (font (11.0f));
    for (int db = (int) kBottomDb; db <= (int) kTopDb; db += 6)
    {
        const float y = yOf ((float) db);
        g.setColour (colour::line.withAlpha (db == 0 ? 0.9f : 0.4f));
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (colour::dim);
        g.drawText ((db > 0 ? "+" : "") + juce::String (db), juce::Rectangle<float> (2.0f, y - 7.0f, 30.0f, 14.0f), juce::Justification::centredRight);
    }
    for (const auto& [hz, text] : { std::pair (50.0f, "50"), std::pair (100.0f, "100"), std::pair (200.0f, "200"), std::pair (500.0f, "500"), std::pair (1000.0f, "1k"),
                                    std::pair (2000.0f, "2k"), std::pair (5000.0f, "5k"), std::pair (10000.0f, "10k") })
    {
        const float x = xOf (hz);
        g.setColour (colour::line.withAlpha (0.4f));
        g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
        g.setColour (colour::dim);
        g.drawText (text, juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 3.0f, 40.0f, 14.0f), juce::Justification::centred);
    }
    if (! eq.hasProfile())
    {
        g.setColour (colour::dim);
        g.setFont (font (13.5f));
        g.drawText (utf8 ("Aucun profil : le son sort tel quel"), plot, juce::Justification::centred);
        return;
    }

    juce::Path line;
    constexpr int kPoints = 300;
    for (int i = 0; i <= kPoints; ++i)
    {
        const float hz = kLowHz * std::pow (kHighHz / kLowHz, (float) i / kPoints);
        const juce::Point point { xOf (hz), yOf (eq.responseDb (hz)) };
        i == 0 ? line.startNewSubPath (point) : line.lineTo (point);
    }
    g.setColour (eq.on ? colour::ledGreen : colour::dim);
    g.strokePath (line, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved));
}

// --- Panneau --------------------------------------------------------------------------------
EqPanel::EqPanel (ConsoleController& c, const AppSettings& s, HeadphoneLibrary& l, Change onChange) : console (c), settings (s), library (l), change (std::move (onChange))
{
    for (size_t b = 0; b < outputs.size(); ++b)
    {
        outputs[b].setTooltip (utf8 ("Chaque sortie a son propre profil"));
        outputs[b].setColour (juce::TextButton::buttonOnColourId, colour::accent);
        outputs[b].onClick = [this, b] { show ((int) b); };
        addAndMakeVisible (outputs[b]);
    }
    setUp (card, 13.0f, false, colour::dim);
    setUp (profile, 15.0f, true, colour::silkscreen);
    setUp (info, 13.0f, false, colour::dim);
    setUp (credit, 12.0f, false, colour::dim);
    info.setJustificationType (juce::Justification::centredLeft);
    credit.setJustificationType (juce::Justification::topLeft);
    credit.setMinimumHorizontalScale (1.0f);
    credit.setText (utf8 ("Les mesures viennent du projet libre AutoEq. Le préampli baisse un peu le volume pour que la correction ne sature jamais : remontez la sortie si besoin. "
                          "Vos enregistrements gardent le son d'origine, et la correction n'ajoute aucun retard."),
                    juce::dontSendNotification);

    enabled.onClick = [this]
    {
        auto now  = current();
        now.eq.on = enabled.getToggleState();
        change (bus, std::move (now));
        refresh();
    };
    query.setTextToShowWhenEmpty (utf8 ("Modèle du casque : HD 600, DT 770, Arctis Nova..."), colour::dim);
    query.setFont (font (15.0f));
    query.setIndents (8, 6);
    query.onReturnKey  = [this] { search(); };
    query.onTextChange = [this] { if (library.state() == HeadphoneLibrary::State::ready) fill(); }; // au fil de la frappe
    searchButton.onClick = [this] { search(); };
    useButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2f6f97));
    useButton.onClick    = [this] { use(); };
    importButton.setTooltip (utf8 ("Un fichier « ParametricEQ.txt » d'AutoEq, ou une configuration d'Equalizer APO"));
    importButton.onClick = [this] { import(); };
    removeButton.onClick = [this]
    {
        change (bus, {});
        say (utf8 ("Profil retiré."));
        refresh();
    };
    list.setRowHeight (26);
    for (auto* child : std::initializer_list<juce::Component*> { &card, &profile, &info, &credit, &enabled, &curve, &query, &searchButton, &useButton, &importButton, &removeButton, &list })
        addAndMakeVisible (child);

    setSize (680, 640);
    refresh();
    startTimerHz (10);
}

void EqPanel::show (int wanted)
{
    bus = wanted;
    refresh();
}

void EqPanel::say (const juce::String& text, bool warning)
{
    info.setColour (juce::Label::textColourId, warning ? colour::ledYellow : colour::dim);
    info.setText (text, juce::dontSendNotification);
}

void EqPanel::refresh()
{
    using State = HeadphoneLibrary::State;
    if (const auto result = library.takeResult())
    {
        if (result->eq)
        {
            change (target, { result->headphone.title(), *result->eq });
            say (utf8 ("Appliqué sur ") + kBusNames[(size_t) target] + "." + (result->message.empty() ? juce::String() : " " + utf8 (result->message)));
        }
        else
            say (utf8 ("Profil non chargé. ") + utf8 (result->message), true);
    }
    const auto state = library.state();
    if (searching && state != State::loading)
    {
        searching = false;
        if (state == State::ready)
            fill();
        else
            say (utf8 (library.error()) + utf8 (" Vous pouvez aussi importer un fichier « ParametricEQ.txt »."), true);
    }

    const auto& master = console.state().master;
    const auto used    = console.backend().devicesInUse();
    for (size_t b = 0; b < outputs.size(); ++b)
    {
        const auto role = (int) b == master.monitorBus ? "  CASQUE" : (int) b == master.mainBus ? "  MIX" : (int) b == master.auxBus ? "  AUX" : "";
        outputs[b].setButtonText (juce::String (kBusNames[b]) + role);
        outputs[b].setToggleState ((int) b == bus, juce::dontSendNotification);
        outputs[b].setEnabled (console.status().layout.buses[b]);
    }
    const auto& device = used.outputs[(size_t) bus].name;
    card.setText (device.empty() ? juce::String() : utf8 ("Branché sur ") + utf8 (device), juce::dontSendNotification);

    const auto& now = current();
    enabled.setToggleState (now.eq.on, juce::dontSendNotification);
    enabled.setEnabled (now.eq.hasProfile());
    removeButton.setEnabled (now.eq.hasProfile());
    profile.setText (now.eq.hasProfile() ? utf8 (now.name) + utf8 ("   ·   ") + juce::String (now.eq.numBands) + utf8 (now.eq.numBands > 1 ? " filtres   ·   préampli " : " filtre   ·   préampli ") + formatDb (now.eq.preampDb) + " dB"
                                         : juce::String ("Cherchez votre casque ci-dessous."),
                     juce::dontSendNotification);
    curve.set (now.eq);
    searchButton.setEnabled (state != State::loading);
    useButton.setEnabled (list.getSelectedRow() >= 0 && ! library.isDownloading());
}

void EqPanel::search()
{
    if (query.getText().trim().isEmpty())
        return query.grabKeyboardFocus();
    if (library.state() == HeadphoneLibrary::State::ready)
        return fill();
    searching = true;
    library.load();
    say (utf8 ("Téléchargement de la liste des casques..."));
    refresh();
}

void EqPanel::fill()
{
    const auto text = query.getText().trim();
    found = library.search (text.toStdString());
    list.updateContent();
    list.deselectAllRows();
    if (! found.empty())
        list.selectRow (0);
    list.repaint();
    if (text.isEmpty())
        say (juce::String (library.size()) + utf8 (" profils disponibles."));
    else if (found.empty())
        say (utf8 ("Aucun casque ne correspond : essayez seulement la marque, ou le numéro du modèle."), true);
    else
        say (juce::String ((int) found.size()) + utf8 (found.size() > 1 ? " profils. Double-cliquez pour l'utiliser ; les mesures les plus fiables sont en tête." : " profil. Double-cliquez pour l'utiliser."));
}

void EqPanel::use()
{
    const int row = list.getSelectedRow();
    if (row < 0 || row >= getNumRows())
        return;
    say (utf8 ("Téléchargement du profil..."));
    target = bus;
    library.download (found[(size_t) row]);
    refresh();
}

void EqPanel::import()
{
    chooser = std::make_unique<juce::FileChooser> ("Importer une correction", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.txt");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
    {
        const auto file = c.getResult();
        if (file == juce::File())
            return;
        std::string message;
        const auto eq = file.getSize() <= 256 * 1024 ? parseEqText (file.loadFileAsString().toStdString(), message) : std::nullopt;
        if (! eq)
            return say (message.empty() ? utf8 ("Fichier trop volumineux pour une correction.") : utf8 (message), true);
        change (bus, { file.getFileNameWithoutExtension().upToLastOccurrenceOf (" ParametricEQ", false, true).toStdString(), *eq });
        say (utf8 ("Fichier importé.") + (message.empty() ? juce::String() : " " + utf8 (message)), ! message.empty());
        refresh();
    });
}

void EqPanel::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= getNumRows())
        return;
    const auto& h = found[(size_t) row];
    auto area = juce::Rectangle<int> (width, height).reduced (10, 0);
    g.fillAll (selected ? colour::accent.withAlpha (0.28f) : row % 2 == 0 ? colour::groove : colour::section);
    g.setColour (colour::dim);
    g.setFont (font (12.5f));
    g.drawText (utf8 (h.source) + (h.rig.empty() ? juce::String() : ", " + utf8 (h.rig)) + (h.isInEar() ? utf8 ("  ·  intra") : juce::String()), area.removeFromRight (area.getWidth() * 2 / 5), juce::Justification::centredRight, true);
    g.setColour (colour::silkscreen);
    g.setFont (font (14.0f));
    g.drawText (utf8 (h.name), area, juce::Justification::centredLeft, true);
}

void EqPanel::resized()
{
    auto area = getLocalBounds().reduced (20, 14);
    auto row  = area.removeFromTop (30);
    for (auto& b : outputs)
        b.setBounds (row.removeFromLeft (100).reduced (1));
    card.setBounds (area.removeFromTop (24));
    area.removeFromTop (8);
    enabled.setBounds (area.removeFromTop (26));
    profile.setBounds (area.removeFromTop (24));
    area.removeFromTop (6);
    curve.setBounds (area.removeFromTop (170));
    area.removeFromTop (12);
    row = area.removeFromTop (30);
    searchButton.setBounds (row.removeFromRight (130));
    query.setBounds (row.withTrimmedRight (8));
    info.setBounds (area.removeFromTop (26));

    credit.setBounds (area.removeFromBottom (48));
    area.removeFromBottom (6);
    row = area.removeFromBottom (30);
    useButton.setBounds (row.removeFromLeft (190));
    row.removeFromLeft (6);
    importButton.setBounds (row.removeFromLeft (200));
    removeButton.setBounds (row.removeFromRight (160));
    area.removeFromBottom (8);
    list.setBounds (area);
}

void EqPanel::paint (juce::Graphics& g) { g.fillAll (colour::chassis); }
} // namespace c1202::ui
