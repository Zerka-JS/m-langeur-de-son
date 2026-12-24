// Têtes de piste, à gauche de la ligne de temps, et mixage des pistes, sous elle.
#pragma once

#include "StudioTimeline.h"

namespace c1202::ui
{
juce::String recordSourceName (const ConsoleController&, RecordSource);
juce::PopupMenu recordSourceMenu (const ConsoleController&, RecordSource current, std::function<void (RecordSource)> choose);

// Base des deux panneaux : une commande par piste, gardée tant que sa piste existe.
class TrackList : public juce::Component
{
protected:
    TrackList (ConsoleController& c, StudioController& s, StudioLayout& l) : console (c), studio (s), layout (l) {}

    // Suit la liste des pistes. Renvoie true si elle a changé depuis le dernier appel. Les commandes des
    // pistes qui restent ne sont pas recréées : un menu ou une saisie en cours survit à la fin d'un import.
    template <typename Item, typename Make> bool follow (std::vector<std::unique_ptr<Item>>& items, Make&& make)
    {
        const auto& tracks = studio.project().tracks;
        if (std::equal (tracks.begin(), tracks.end(), items.begin(), items.end(), [] (const auto& t, const auto& i) { return t.id == i->id; }))
            return false;
        std::vector<std::unique_ptr<Item>> next;
        for (const auto& t : tracks)
        {
            const auto old = std::find_if (items.begin(), items.end(), [&t] (const auto& i) { return i != nullptr && i->id == t.id; });
            next.push_back (old != items.end() ? std::move (*old) : make (t.id));
        }
        items = std::move (next);
        return true;
    }
    void showTrackMenu (std::uint64_t track, juce::Component& from);
    void rename (std::uint64_t track, const juce::String&);
    template <typename Change> void edit (std::uint64_t track, const char* what, Change&& change, bool continuous = false)
    {
        studio.edit (what, [&] (StudioProject& p) { if (auto* t = p.track (track)) change (*t); }, continuous ? what + std::to_string (track) : std::string());
    }

    ConsoleController& console;
    StudioController& studio;
    StudioLayout& layout;
};

class TrackHeaders final : public TrackList
{
public:
    static constexpr int kWidth = 236;

    TrackHeaders (ConsoleController&, StudioController&, StudioLayout&);
    ~TrackHeaders() override;
    void refresh();
    std::function<StereoLevel (int slot)> meterOf; // les niveaux sont relevés une seule fois, par le mixage
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    class Header;
    std::vector<std::unique_ptr<Header>> headers;
    int shownTop = -1, shownHeight = -1;
};

class TrackMixer final : public TrackList
{
public:
    static constexpr int kHeight = 262;

    TrackMixer (ConsoleController&, StudioController&, StudioLayout&);
    ~TrackMixer() override;
    void refresh();
    void readMeters(); // même fermé : les têtes de piste montrent aussi le niveau
    StereoLevel level (int slot) const { return levels[(size_t) slot]; }
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    class Strip;
    std::vector<std::unique_ptr<Strip>> strips;
    juce::Component row;
    juce::Viewport viewport;
    std::array<StereoLevel, kMaxStudioTracks> levels {};
};
} // namespace c1202::ui
