// Ligne de temps du studio : règle, clips, fondus, automation et tête de lecture.
#pragma once

#include "MediaUi.h"
#include "control/StudioController.h"

#include <set>

namespace c1202::ui
{
// Ce que partagent les panneaux du studio : défilement, zoom, magnétisme et sélection.
struct StudioLayout
{
    static constexpr int kTrackHeight = 84, kCurveHeight = 62, kRulerHeight = 34;
    enum class Snap { off, bar, beat, half, quarter };

    double pixelsPerSecond = 40.0, left = 0.0; // secondes au bord gauche
    int top = 0;                               // pixels défilés
    Snap snap = Snap::beat;
    std::set<std::uint64_t> clips; // sélection
    std::uint64_t track = 0;       // piste active
    std::uint32_t version = 0;     // change avec tout ce qui précède

    static int heightOf (const StudioTrack& t) noexcept { return kTrackHeight + (t.automationShown ? kCurveHeight : 0); }
    static int totalHeight (const StudioProject&);
    double snapped (const StudioProject&, double seconds) const;
};

class StudioTimeline final : public juce::Component, public juce::SettableTooltipClient
{
public:
    static constexpr double kMinZoom = 0.5, kMaxZoom = 2000.0;

    StudioTimeline (StudioController&, StudioLayout&);

    void refresh();
    void zoomAround (float x, double factor);
    void showAll();
    bool isDragging() const { return held.grip != Grip::none; }
    std::function<void()> onImport;

    // --- Commandes d'édition, sur la sélection ---
    void split();     // à la tête de lecture ; sans sélection, tous les clips qu'elle traverse
    void duplicate();
    void removeSelected();
    void copy();
    void paste();
    void selectAll();

    double timeAt (float x) const { return layout.left + (double) x / layout.pixelsPerSecond; }
    std::uint64_t trackAt (float y) const; // 0 sous la dernière piste

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class Grip { none, seek, loop, loopStart, loopEnd, body, trimStart, trimEnd, fadeIn, fadeOut, curve, marquee };
    struct Target
    {
        Grip grip = Grip::none;
        std::uint64_t track = 0, clip = 0;
        int point = -1; // de l'automation
    };
    struct Row { const StudioTrack* track; int y; };

    float xFor (double seconds) const { return (float) ((seconds - layout.left) * layout.pixelsPerSecond); }
    std::vector<Row> rows() const;
    juce::Rectangle<float> clipArea (const StudioClip&, int rowY) const;
    Target targetAt (juce::Point<float>) const;
    double snapped (double seconds, const juce::ModifierKeys&) const;
    float curveY (int rowY, float db) const;
    float curveDb (int rowY, float y) const;

    void paintRuler (juce::Graphics&);
    void paintGrid (juce::Graphics&, int height);
    void paintClip (juce::Graphics&, const StudioTrack&, const StudioClip&, juce::Rectangle<float>);
    void paintCurve (juce::Graphics&, const StudioTrack&, int rowY);
    void showClipMenu (std::uint64_t clip);
    void showLaneMenu (std::uint64_t track, double time);
    void changed() { ++layout.version; }
    // Tout un geste de souris ne fait qu'une étape d'annulation.
    template <typename Change> void gesture (const std::string& what, Change&& change) { studio.edit (what, change, "geste " + std::to_string (gestureId)); }

    StudioController& studio;
    StudioLayout& layout;

    Target held;
    std::uint64_t gestureId = 0;
    std::vector<std::pair<StudioClip, std::uint64_t>> original; // clips tenus et leur piste, au début du geste
    juce::Rectangle<float> marquee;
    std::set<std::uint64_t> selectedBefore;
    bool moved = false, copying = false;
    std::vector<std::pair<int, StudioClip>> clipboard; // rang de la piste, clip

    std::uint32_t seenRevision = 0, seenVersion = 0;
    float playhead = -10.0f;
    bool wasPlaying = false, waiting = false;
};
} // namespace c1202::ui
