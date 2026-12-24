#include "TrackBrowser.h"

#include "host/AudioFiles.h"

namespace c1202::ui
{
namespace
{
constexpr int kPlaces = 128, kBar = 26, kDeckButton = 30, kBpmWidth = 56, kTypeWidth = 48;
constexpr size_t kMaxFound = 5000;

juce::File firstMusicFolder()
{
    for (const auto place : { juce::File::userMusicDirectory, juce::File::userHomeDirectory })
        if (const auto f = juce::File::getSpecialLocation (place); f.isDirectory())
            return f;
    return {};
}
} // namespace

TrackBrowser::TrackBrowser (DjController& d, const juce::File& r) : dj (d), recordings (r)
{
    list.setRowHeight (24);
    list.setColour (juce::ListBox::backgroundColourId, colour::groove);
    path.setFont (font (12.5f));
    path.setColour (juce::Label::textColourId, colour::dim);
    path.setMinimumHorizontalScale (0.8f);
    search.setTextToShowWhenEmpty ("Rechercher, sous-dossiers compris", colour::dim);
    search.setFont (font (13.0f));
    search.setIndents (6, 4);
    search.onTextChange = [this] { startScan(); };
    search.onEscapeKey  = [this] { search.clear(); list.grabKeyboardFocus(); };
    search.onReturnKey  = [this] { list.grabKeyboardFocus(); list.selectRow (0); };
    music.onClick = [this] { openFolder (firstMusicFolder()); };
    home.onClick  = [this] { openFolder (juce::File::getSpecialLocation (juce::File::userHomeDirectory)); };
    sets.onClick  = [this] { recordings.createDirectory(); openFolder (recordings); };
    other.onClick = [this] { chooseFolder(); };
    up.onClick    = [this] { openFolder (folder.getParentDirectory()); };
    for (auto* child : std::initializer_list<juce::Component*> { &music, &home, &sets, &other, &up, &path, &search, &list })
        addAndMakeVisible (child);

    const auto last = juce::File::isAbsolutePath (utf8 (dj.folder)) ? juce::File (utf8 (dj.folder)) : juce::File();
    openFolder (last.isDirectory() ? last : firstMusicFolder());
}

void TrackBrowser::openFolder (const juce::File& f)
{
    if (! f.isDirectory())
        return;
    folder    = f;
    dj.folder = f.getFullPathName().toStdString();
    auto shown = f.getFullPathName();
   #if JUCE_LINUX
    if (const auto root = juce::File::getSpecialLocation (juce::File::userHomeDirectory); f.isAChildOf (root))
        shown = "~/" + f.getRelativePathFrom (root);
   #endif
    path.setText (shown, juce::dontSendNotification);
    path.setTooltip (f.getFullPathName());
    search.setText ({}, juce::dontSendNotification);
    startScan();
}

void TrackBrowser::startScan()
{
    entries.clear();
    list.updateContent();
    list.deselectAllRows();
    list.setVisible (false);
    repaint();
    scan   = std::make_shared<Scan>();
    worker = std::jthread ([target = scan, from = folder, words = juce::StringArray::fromTokens (search.getText().trim(), true)] (std::stop_token token)
    {
        // Avec une recherche, on descend dans tous les sous-dossiers.
        const bool searching = ! words.isEmpty();
        size_t count = 0;
        for (const auto& item : juce::RangedDirectoryIterator (from, searching, "*", searching ? juce::File::findFiles : juce::File::findFilesAndDirectories))
        {
            if (token.stop_requested() || count >= kMaxFound)
                break;
            const auto file = item.getFile();
            if (item.isHidden() || (! item.isDirectory() && ! audiofiles::canRead (file)))
                continue;
            const auto name = file.getFileName();
            if (std::any_of (words.begin(), words.end(), [&name] (const juce::String& w) { return ! name.containsIgnoreCase (w); }))
                continue;
            const std::scoped_lock lock (target->mutex);
            target->found.push_back ({ file, item.isDirectory() });
            ++count;
        }
        target->finished = true;
    });
}

void TrackBrowser::refresh()
{
    // Les lignes montrent aussi l'état des platines et le tempo trouvé.
    std::string now;
    for (int d = 0; d < kNumDecks; ++d)
    {
        const auto& deck = dj.deck (d);
        now += deck.path + "|" + (deck.next != nullptr ? deck.next->path : std::string()) + "|" + (deck.playing ? "1" : "0") + "|" + std::to_string (deck.info.bpm) + "|";
    }
    if (now != shownDecks)
    {
        shownDecks = std::move (now);
        list.repaint();
    }
    if (scan == nullptr)
        return;
    const bool finished = scan->finished;
    std::vector<Entry> fresh;
    {
        const std::scoped_lock lock (scan->mutex);
        fresh.swap (scan->found);
    }
    if (finished)
        scan.reset();
    if (! fresh.empty())
    {
        const auto selected = list.getSelectedRow();
        const auto kept     = selected >= 0 ? entries[(size_t) selected].file : juce::File();
        entries.insert (entries.end(), fresh.begin(), fresh.end());
        std::sort (entries.begin(), entries.end(), [] (const Entry& a, const Entry& b)
        {
            return a.folder != b.folder ? a.folder : a.file.getFileName().compareNatural (b.file.getFileName()) < 0;
        });
        list.updateContent();
        if (const auto it = std::find_if (entries.begin(), entries.end(), [&kept] (const Entry& e) { return e.file == kept; }); selected >= 0 && it != entries.end())
            list.selectRow ((int) (it - entries.begin()), true);
        list.repaint();
    }
    list.setVisible (! entries.empty());
    if (finished)
        repaint();
}

void TrackBrowser::open (int row)
{
    if (row < 0 || row >= getNumRows())
        return;
    const auto entry = entries[(size_t) row]; // copie : ouvrir un dossier vide la liste
    if (entry.folder)
        return openFolder (entry.file);
    // Sur la platine libre ; si les deux jouent, on ne coupe rien.
    for (const bool emptyOnly : { true, false })
        for (int d = 0; d < kNumDecks; ++d)
            if (! dj.deck (d).playing && ! (emptyOnly && (dj.deck (d).isLoaded() || dj.deck (d).next != nullptr)))
                return onLoad (d, entry.file);
}

void TrackBrowser::chooseFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Choisir un dossier de musique", folder);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                [safe = SafePointer (this)] (const juce::FileChooser& c) { if (safe != nullptr) safe->openFolder (c.getResult()); });
}

juce::var TrackBrowser::getDragSourceDescription (const juce::SparseSet<int>& rows)
{
    if (rows.isEmpty() || entries[(size_t) rows[0]].folder)
        return {};
    return entries[(size_t) rows[0]].file.getFullPathName();
}

juce::String TrackBrowser::getTooltipForRow (int row) { return row >= 0 && row < getNumRows() ? entries[(size_t) row].file.getFullPathName() : juce::String(); }

void TrackBrowser::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (row < 0 || row >= getNumRows() || entries[(size_t) row].folder)
        return;
    const int fromRight = list.getVisibleRowWidth() - e.x; // boutons A et B, au bout de la ligne
    if (fromRight >= 0 && fromRight < 2 * kDeckButton)
        onLoad (fromRight < kDeckButton ? 1 : 0, entries[(size_t) row].file);
}

void TrackBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= getNumRows())
        return;
    const auto& e = entries[(size_t) row];
    auto area = juce::Rectangle<int> (width, height);
    g.fillAll (selected ? colour::accent.withAlpha (0.28f) : row % 2 == 0 ? colour::groove : colour::section);

    const auto file = e.file.getFullPathName().toStdString();
    int on = -1;
    for (int d = 0; d < kNumDecks; ++d)
        if (dj.deck (d).path == file || (dj.deck (d).next != nullptr && dj.deck (d).next->path == file))
            on = d;
    if (e.folder)
    {
        g.setColour (colour::knobAux);
        g.fillRoundedRectangle (juce::Rectangle<float> (8.0f, (float) height * 0.32f, 15.0f, 10.0f), 1.5f);
        g.fillRect (8.0f, (float) height * 0.24f, 7.0f, 3.0f);
        g.setColour (colour::silkscreen);
        g.setFont (font (13.5f, true));
        g.drawText (e.file.getFileName(), area.withTrimmedLeft (32), juce::Justification::centredLeft, true);
        return;
    }
    for (int d = kNumDecks - 1; d >= 0; --d)
    {
        const auto box   = area.removeFromRight (kDeckButton).reduced (3).toFloat();
        const bool loaded = on == d, busy = dj.deck (d).playing;
        g.setColour (deckColour (d).withAlpha (loaded ? 1.0f : busy ? 0.12f : 0.35f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (loaded ? juce::Colour (0xff101214) : colour::silkscreen.withAlpha (busy ? 0.4f : 1.0f));
        g.setFont (font (12.0f, true));
        g.drawText (d == 0 ? "A" : "B", box, juce::Justification::centred);
    }
    g.setFont (font (12.5f));
    g.setColour (colour::dim);
    g.drawText (e.file.getFileExtension().substring (1).toUpperCase(), area.removeFromRight (kTypeWidth), juce::Justification::centredRight);
    const auto known = dj.known (file);
    g.drawText (known && known->bpm > 0.0 ? formatBpm (known->bpm) : juce::String(), area.removeFromRight (kBpmWidth), juce::Justification::centredRight);
    g.setColour (on >= 0 ? deckColour (on) : colour::silkscreen);
    g.setFont (font (13.5f, on >= 0));
    g.drawText (e.file.getFileNameWithoutExtension(), area.withTrimmedLeft (12), juce::Justification::centredLeft, true);
}

void TrackBrowser::resized()
{
    auto area   = getLocalBounds().reduced (4);
    auto places = area.removeFromLeft (kPlaces);
    area.removeFromLeft (6);
    for (auto* b : { &music, &home, &sets, &other })
    {
        b->setBounds (places.removeFromTop (28).reduced (0, 1));
        places.removeFromTop (2);
    }
    auto bar = area.removeFromTop (kBar);
    up.setBounds (bar.removeFromLeft (30).reduced (0, 1));
    search.setBounds (bar.removeFromRight (std::min (280, bar.getWidth() / 2)).reduced (0, 1));
    path.setBounds (bar.reduced (4, 0));
    area.removeFromTop (3);
    list.setBounds (area);
}

void TrackBrowser::paint (juce::Graphics& g)
{
    g.fillAll (colour::section);
    if (entries.empty())
    {
        g.setColour (colour::dim);
        g.setFont (font (13.5f));
        g.drawFittedText (scan != nullptr ? utf8 ("Recherche en cours...") : utf8 ("Aucun fichier audio ici. Choisissez un autre dossier, ou déposez un morceau sur une platine."),
                          list.getBounds().reduced (20, 0), juce::Justification::centred, 2);
    }
}
} // namespace c1202::ui
