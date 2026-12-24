#include "StudioTimeline.h"

#include "core/util/FaderTaper.h"

namespace c1202::ui
{
namespace
{
constexpr float kClipTitle = 15.0f, kEdge = 6.0f, kHandle = 10.0f, kLoopBand = 12.0f;
constexpr double kShortestLoop = 0.05;
} // namespace

// --- Disposition ----------------------------------------------------------------------------
int StudioLayout::totalHeight (const StudioProject& p)
{
    int h = 0;
    for (const auto& t : p.tracks)
        h += heightOf (t);
    return h;
}

double StudioLayout::snapped (const StudioProject& p, double seconds) const
{
    double grid = 0.0;
    switch (snap)
    {
        case Snap::off:     return seconds;
        case Snap::bar:     grid = p.bar(); break;
        case Snap::beat:    grid = p.beat(); break;
        case Snap::half:    grid = p.beat() / 2.0; break;
        case Snap::quarter: grid = p.beat() / 4.0; break;
    }
    return std::max (0.0, std::round (seconds / grid) * grid);
}

StudioTimeline::StudioTimeline (StudioController& s, StudioLayout& l) : studio (s), layout (l)
{
    setOpaque (true);
    setTitle ("Ligne de temps");
}

std::vector<StudioTimeline::Row> StudioTimeline::rows() const
{
    std::vector<Row> list;
    int y = StudioLayout::kRulerHeight - layout.top;
    for (const auto& t : studio.project().tracks)
    {
        list.push_back ({ &t, y });
        y += StudioLayout::heightOf (t);
    }
    return list;
}

juce::Rectangle<float> StudioTimeline::clipArea (const StudioClip& c, int y) const
{
    const float from = xFor (c.start), to = xFor (c.end());
    return { from, (float) y + 2.0f, std::max (2.0f, to - from), (float) StudioLayout::kTrackHeight - 5.0f };
}

std::uint64_t StudioTimeline::trackAt (float y) const
{
    for (const auto& row : rows())
        if (y >= (float) row.y && y < (float) (row.y + StudioLayout::heightOf (*row.track)))
            return row.track->id;
    return 0;
}

float StudioTimeline::curveY (int y, float db) const
{
    const float top = (float) (y + StudioLayout::kTrackHeight) + 5.0f, height = (float) StudioLayout::kCurveHeight - 11.0f;
    return top + height * (1.0f - faderDbToPosition (db));
}

float StudioTimeline::curveDb (int y, float at) const
{
    const float top = (float) (y + StudioLayout::kTrackHeight) + 5.0f, height = (float) StudioLayout::kCurveHeight - 11.0f;
    const float db  = faderPositionToDb (juce::jlimit (0.0f, 1.0f, 1.0f - (at - top) / height));
    return std::abs (db) < 0.7f ? 0.0f : std::round (db * 10.0f) / 10.0f; // 0 dB s'attrape facilement
}

double StudioTimeline::snapped (double seconds, const juce::ModifierKeys& mods) const
{
    return mods.isCtrlDown() ? std::max (0.0, seconds) : layout.snapped (studio.project(), seconds); // Ctrl : sans magnétisme
}

// --- Suivi ----------------------------------------------------------------------------------
void StudioTimeline::refresh()
{
    const auto& p = studio.project();
    std::erase_if (layout.clips, [&p] (auto id) { return p.clip (id) == nullptr; });
    if (layout.track != 0 && p.track (layout.track) == nullptr)
        layout.track = 0;

    const double position = studio.position();
    const bool playing = studio.isPlaying();
    // En lecture, la vue tourne la page quand la tête en sort.
    if (playing && held.grip == Grip::none)
        if (const double width = getWidth() / layout.pixelsPerSecond; position > layout.left + width || (! wasPlaying && position < layout.left))
        {
            layout.left = std::max (0.0, position - width * 0.05);
            changed();
        }
    wasPlaying = playing;

    const auto takes = studio.liveTakes();
    // Des sons encore en cours de lecture : leur dessin arrivera.
    const bool wait = std::any_of (p.tracks.begin(), p.tracks.end(), [this] (const auto& t)
    {
        return std::any_of (t.clips.begin(), t.clips.end(), [this] (const auto& c) { const auto* m = studio.media (c.path); return m != nullptr && ! m->isReady() && ! m->hasFailed(); });
    });
    const float x = xFor (position);
    if (seenRevision != studio.revision() || seenVersion != layout.version || ! takes.empty() || wait || waiting)
        repaint();
    else if (std::abs (x - playhead) > 0.2f)
        for (const float at : { x, playhead })
            repaint (juce::Rectangle<float> (at - 7.0f, 0.0f, 14.0f, (float) getHeight()).getSmallestIntegerContainer());
    seenRevision = studio.revision();
    seenVersion  = layout.version;
    playhead     = x;
    waiting      = wait;
}

void StudioTimeline::zoomAround (float x, double factor)
{
    const double fixed = timeAt (x);
    layout.pixelsPerSecond = juce::jlimit (kMinZoom, kMaxZoom, layout.pixelsPerSecond * factor);
    layout.left = std::max (0.0, fixed - (double) x / layout.pixelsPerSecond);
    changed();
}

void StudioTimeline::showAll()
{
    const double length = std::max (4.0, studio.project().end());
    layout.pixelsPerSecond = juce::jlimit (kMinZoom, kMaxZoom, (getWidth() - 30) / length);
    layout.left = 0.0;
    changed();
}

// --- Dessin ---------------------------------------------------------------------------------
void StudioTimeline::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff191b1e));
    const auto& p = studio.project();
    const auto all = rows();
    const int height = getHeight();
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (0, StudioLayout::kRulerHeight, getWidth(), height);
        for (const auto& row : all)
        {
            const auto lane = juce::Rectangle<int> (0, row.y, getWidth(), StudioLayout::heightOf (*row.track));
            if (! g.clipRegionIntersects (lane))
                continue;
            g.setColour (row.track->id == layout.track ? juce::Colour (0xff282c32) : juce::Colour (0xff212429));
            g.fillRect (lane.withTrimmedBottom (1));
        }
        paintGrid (g, height);
        for (const auto& row : all)
        {
            if (! g.clipRegionIntersects ({ 0, row.y, getWidth(), StudioLayout::heightOf (*row.track) }))
                continue;
            for (const auto& c : row.track->clips)
                if (const auto area = clipArea (c, row.y); g.clipRegionIntersects (area.getSmallestIntegerContainer().expanded (1)))
                    paintClip (g, *row.track, c, area);
            if (row.track->automationShown)
                paintCurve (g, *row.track, row.y);
        }
        for (const auto& take : studio.liveTakes()) // la prise se dessine pendant qu'on joue
            for (const auto& row : all)
                if (row.track->id == take.track)
                {
                    const double from = std::max (0.0, take.start);
                    const auto area = juce::Rectangle<float> (xFor (from), (float) row.y + 2.0f, (float) ((take.start + take.length - from) * layout.pixelsPerSecond), (float) StudioLayout::kTrackHeight - 5.0f);
                    g.setColour (colour::ledRed.withAlpha (0.28f));
                    g.fillRect (area);
                    g.setColour (colour::ledRed.brighter (0.3f));
                    const float middle = area.getCentreY(), w = std::max (1.0f, (float) (take.secondsPerPeak * layout.pixelsPerSecond));
                    for (size_t i = 0; i < take.peaks->size(); ++i)
                        if (const float x = xFor (take.start + (double) i * take.secondsPerPeak); x > -2.0f && x >= area.getX() && x < (float) getWidth())
                            g.fillRect (x, middle - (*take.peaks)[i] * area.getHeight() * 0.45f, w, std::max (1.0f, (*take.peaks)[i] * area.getHeight() * 0.9f));
                    g.drawRect (area, 1.0f);
                }
        if (held.grip == Grip::marquee && ! marquee.isEmpty())
        {
            g.setColour (colour::accent.withAlpha (0.18f));
            g.fillRect (marquee);
            g.setColour (colour::accent);
            g.drawRect (marquee, 1.0f);
        }
        if (all.empty())
        {
            g.setColour (colour::dim);
            g.setFont (font (16.0f));
            g.drawFittedText (utf8 ("Déposez ici vos fichiers audio : chacun aura sa piste.\nOu ajoutez une piste d'enregistrement avec « + Piste »."),
                              getLocalBounds().withTrimmedTop (StudioLayout::kRulerHeight).reduced (20), juce::Justification::centred, 4);
        }
    }
    paintRuler (g);
    if (const float x = xFor (studio.position()); x > -8.0f && x < (float) getWidth() + 8.0f)
    {
        const auto tint = studio.isRecording() ? colour::ledRed : juce::Colours::white;
        g.setColour (tint);
        g.fillRect (x - 0.75f, kLoopBand, 1.5f, (float) height);
        juce::Path head;
        head.addTriangle (x - 6.0f, kLoopBand, x + 6.0f, kLoopBand, x, kLoopBand + 9.0f);
        g.fillPath (head);
    }
    if (p.looping)
    {
        g.setColour (colour::ledGreen.withAlpha (0.05f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (p.loopStart), (float) StudioLayout::kRulerHeight, xFor (p.loopEnd), (float) height));
    }
}

void StudioTimeline::paintGrid (juce::Graphics& g, int height)
{
    const auto& p = studio.project();
    const double beatPixels = p.beat() * layout.pixelsPerSecond;
    // On n'affiche que les traits qui respirent : quarts de temps, temps, mesures, puis groupes de mesures.
    double step = p.beat() / 4.0;
    int perBar  = p.beatsPerBar * 4;
    if (beatPixels / 4.0 < 9.0) { step = p.beat(); perBar = p.beatsPerBar; }
    if (beatPixels < 9.0) { step = p.bar(); perBar = 1; }
    while (step * layout.pixelsPerSecond < 9.0) step *= 2.0;
    const auto clip = g.getClipBounds();
    const auto first = (juce::int64) std::floor (timeAt ((float) clip.getX()) / step), last = (juce::int64) std::ceil (timeAt ((float) clip.getRight()) / step);
    for (auto i = std::max<juce::int64> (0, first); i <= last; ++i)
    {
        const bool bar = i % perBar == 0, beat = perBar <= p.beatsPerBar || i % 4 == 0;
        g.setColour (juce::Colours::white.withAlpha (bar ? 0.13f : beat ? 0.06f : 0.03f));
        g.fillRect (xFor ((double) i * step), 0.0f, 1.0f, (float) height);
    }
}

void StudioTimeline::paintRuler (juce::Graphics& g)
{
    const auto& p = studio.project();
    const auto area = juce::Rectangle<float> (0.0f, 0.0f, (float) getWidth(), (float) StudioLayout::kRulerHeight);
    g.setColour (colour::section);
    g.fillRect (area);
    g.setColour (colour::groove);
    g.fillRect (area.withHeight (kLoopBand));
    const auto loop = juce::Rectangle<float>::leftTopRightBottom (xFor (p.loopStart), 1.0f, xFor (p.loopEnd), kLoopBand - 1.0f);
    g.setColour (colour::ledGreen.withAlpha (p.looping ? 0.9f : 0.28f));
    g.fillRoundedRectangle (loop, 2.0f);

    double bars = 1.0;
    while (p.bar() * bars * layout.pixelsPerSecond < 64.0) bars *= 2.0;
    const double step = p.bar() * bars;
    g.setFont (font (11.5f));
    for (auto i = std::max<juce::int64> (0, (juce::int64) std::floor (layout.left / step)); (double) i * step < timeAt ((float) getWidth()); ++i)
    {
        const float x = xFor ((double) i * step);
        g.setColour (colour::dim);
        g.fillRect (x, kLoopBand, 1.0f, area.getHeight() - kLoopBand);
        g.setColour (colour::silkscreen);
        const auto text = juce::String (1 + i * (juce::int64) bars);
        g.drawText (text, juce::Rectangle<float> (x + 4.0f, kLoopBand, 40.0f, 21.0f), juce::Justification::centredLeft);
        g.setColour (colour::dim);
        g.drawText (formatTime ((double) i * step, 0), juce::Rectangle<float> (x + 8.0f + 7.0f * (float) text.length(), kLoopBand + 1.0f, 50.0f, 21.0f), juce::Justification::centredLeft);
    }
    g.setColour (colour::line);
    g.fillRect (area.withTop (area.getBottom() - 1.0f));
}

void StudioTimeline::paintClip (juce::Graphics& g, const StudioTrack& track, const StudioClip& c, juce::Rectangle<float> area)
{
    const auto tint = trackColour (track.colour);
    const bool selected = layout.clips.contains (c.id);
    const float alpha = c.mute || track.mute ? 0.35f : 1.0f;
    g.setColour (tint.withMultipliedBrightness (selected ? 0.50f : 0.33f).withMultipliedAlpha (alpha));
    g.fillRect (area);
    const auto body = area.withTrimmedTop (kClipTitle);

    const auto* media = studio.media (c.path);
    if (media != nullptr && media->isReady())
    {
        const auto wave = tint.brighter (selected ? 0.7f : 0.35f).withMultipliedAlpha (alpha);
        drawWaveform (g, body, *media, { c.offset, 1.0 / layout.pixelsPerSecond }, dbToGain (c.gainDb), wave);
        // Fondus : la part retirée est assombrie.
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        const float in = (float) (c.fadeIn * layout.pixelsPerSecond), out = (float) (c.fadeOut * layout.pixelsPerSecond);
        juce::Path shade;
        if (in > 0.5f)
            shade.addTriangle (body.getX(), body.getY(), body.getX() + in, body.getY(), body.getX(), body.getBottom());
        if (out > 0.5f)
            shade.addTriangle (body.getRight(), body.getY(), body.getRight() - out, body.getY(), body.getRight(), body.getBottom());
        g.fillPath (shade);
    }
    else
    {
        const bool lost = media != nullptr && media->hasFailed();
        g.setColour (lost ? colour::ledRed : colour::dim);
        g.setFont (font (12.0f));
        g.drawText (lost ? utf8 (media->error) : juce::String ("Chargement..."), body.reduced (6.0f, 0.0f), juce::Justification::centredLeft, true);
    }

    g.setColour (tint.withMultipliedAlpha (alpha));
    g.fillRect (area.withHeight (kClipTitle));
    g.setColour (juce::Colour (0xff101214));
    g.setFont (font (11.0f, true));
    auto title = utf8 (c.name);
    if (c.mute)
        title = utf8 ("(muet) ") + title;
    if (c.gainDb != 0.0f)
        title << "  " << formatDb (c.gainDb) << " dB";
    g.drawText (title, area.withHeight (kClipTitle).withLeft (std::max (area.getX(), 0.0f)).reduced (4.0f, 0.0f), juce::Justification::centredLeft, true);

    if (selected && area.getWidth() > 30.0f) // poignées de fondu
        for (const float x : { area.getX() + (float) (c.fadeIn * layout.pixelsPerSecond), area.getRight() - (float) (c.fadeOut * layout.pixelsPerSecond) })
        {
            const auto handle = juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ juce::jlimit (area.getX() + 4.0f, area.getRight() - 4.0f, x), body.getY() + 4.0f });
            g.setColour (juce::Colours::white);
            g.fillRect (handle);
            g.setColour (juce::Colours::black);
            g.drawRect (handle, 1.0f);
        }
    g.setColour (selected ? juce::Colours::white : juce::Colours::black.withAlpha (0.6f));
    g.drawRect (area, selected ? 1.5f : 1.0f);
}

void StudioTimeline::paintCurve (juce::Graphics& g, const StudioTrack& track, int y)
{
    const auto lane = juce::Rectangle<float> (0.0f, (float) (y + StudioLayout::kTrackHeight), (float) getWidth(), (float) StudioLayout::kCurveHeight - 1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.28f));
    g.fillRect (lane);
    g.setColour (juce::Colours::white.withAlpha (0.18f));
    g.fillRect (0.0f, curveY (y, 0.0f), lane.getWidth(), 1.0f);

    const auto tint = trackColour (track.colour).brighter (0.3f).withMultipliedAlpha (track.automationOn ? 1.0f : 0.35f);
    juce::Path line;
    line.startNewSubPath (0.0f, curveY (y, automationAt (track.volumeCurve, layout.left)));
    for (const auto& point : track.volumeCurve)
        if (const float x = xFor (point.time); x > 0.0f && x < lane.getWidth())
            line.lineTo (x, curveY (y, point.db));
    line.lineTo (lane.getWidth(), curveY (y, automationAt (track.volumeCurve, timeAt (lane.getWidth()))));
    g.setColour (tint);
    g.strokePath (line, juce::PathStrokeType (1.8f));
    for (const auto& point : track.volumeCurve)
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ xFor (point.time), curveY (y, point.db) }));
    g.setFont (font (10.5f));
    if (held.grip == Grip::curve && held.track == track.id && held.point >= 0 && held.point < (int) track.volumeCurve.size())
    {
        const auto& point = track.volumeCurve[(size_t) held.point];
        g.setColour (juce::Colours::white);
        g.drawText (formatDb (point.db, kFaderMinDb) + " dB", juce::Rectangle<float> (xFor (point.time) + 9.0f, curveY (y, point.db) - 14.0f, 70.0f, 13.0f), juce::Justification::centredLeft);
    }
    else if (track.volumeCurve.empty())
    {
        g.setColour (colour::dim);
        g.drawText (utf8 ("Volume : cliquez pour poser des points, clic droit pour en retirer"), lane.reduced (8.0f, 2.0f), juce::Justification::bottomLeft);
    }
}

// --- Souris ---------------------------------------------------------------------------------
StudioTimeline::Target StudioTimeline::targetAt (juce::Point<float> at) const
{
    const auto& p = studio.project();
    if (at.y < kLoopBand)
    {
        if (std::abs (at.x - xFor (p.loopEnd)) < kEdge)
            return { Grip::loopEnd };
        if (std::abs (at.x - xFor (p.loopStart)) < kEdge)
            return { Grip::loopStart };
        return { Grip::loop };
    }
    if (at.y < (float) StudioLayout::kRulerHeight)
        return { Grip::seek };
    for (const auto& row : rows())
    {
        if (at.y < (float) row.y || at.y >= (float) (row.y + StudioLayout::heightOf (*row.track)))
            continue;
        const auto& track = *row.track;
        if (at.y >= (float) (row.y + StudioLayout::kTrackHeight))
        {
            for (size_t i = 0; i < track.volumeCurve.size(); ++i)
                if (at.getDistanceFrom ({ xFor (track.volumeCurve[i].time), curveY (row.y, track.volumeCurve[i].db) }) < 8.0f)
                    return { Grip::curve, track.id, 0, (int) i };
            return { Grip::curve, track.id };
        }
        for (auto c = track.clips.rbegin(); c != track.clips.rend(); ++c) // celui du dessus d'abord
        {
            const auto area = clipArea (*c, row.y);
            if (! area.expanded (1.0f, 0.0f).contains (at))
                continue;
            Target t { Grip::body, track.id, c->id };
            if (area.getWidth() < 3.0f * kEdge)
                return t;
            const bool selected = layout.clips.contains (c->id) && area.getWidth() > 30.0f;
            const float in = area.getX() + (float) (c->fadeIn * layout.pixelsPerSecond), out = area.getRight() - (float) (c->fadeOut * layout.pixelsPerSecond);
            const bool atHandles = selected && at.y >= area.getY() + kClipTitle && at.y < area.getY() + kClipTitle + kHandle;
            if (atHandles && std::abs (at.x - std::max (in, area.getX() + 4.0f)) < kHandle * 0.7f)            t.grip = Grip::fadeIn;
            else if (atHandles && std::abs (at.x - std::min (out, area.getRight() - 4.0f)) < kHandle * 0.7f) t.grip = Grip::fadeOut;
            else if (at.x < area.getX() + kEdge)                                                              t.grip = Grip::trimStart;
            else if (at.x > area.getRight() - kEdge)                                                          t.grip = Grip::trimEnd;
            return t;
        }
        return { Grip::none, track.id };
    }
    return {};
}

void StudioTimeline::mouseMove (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    const auto shape = [&]
    {
        switch (t.grip)
        {
            case Grip::trimStart:
            case Grip::trimEnd:
            case Grip::loopStart:
            case Grip::loopEnd: return juce::MouseCursor::LeftRightResizeCursor;
            case Grip::fadeIn:
            case Grip::fadeOut: return juce::MouseCursor::PointingHandCursor;
            case Grip::curve:   return t.point >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor;
            case Grip::none:
            case Grip::seek:
            case Grip::loop:
            case Grip::body:
            case Grip::marquee: break;
        }
        return juce::MouseCursor::NormalCursor;
    }();
    setMouseCursor (shape);
    setTooltip (t.grip == Grip::loop ? utf8 ("Glisser pour définir la boucle") : t.grip == Grip::fadeIn || t.grip == Grip::fadeOut ? utf8 ("Glisser pour régler le fondu") : juce::String());
}

void StudioTimeline::mouseDown (const juce::MouseEvent& e)
{
    held  = targetAt (e.position);
    moved = false;
    copying = false;
    ++gestureId;
    original.clear();
    const auto& p = studio.project();
    if (held.track != 0)
    {
        layout.track = held.track;
        changed();
    }

    if (held.grip == Grip::curve)
    {
        const int y = [&] { for (const auto& row : rows()) if (row.track->id == held.track) return row.y; return 0; }();
        if (e.mods.isPopupMenu())
        {
            if (held.point >= 0)
                studio.edit ("Automation", [&] (StudioProject& s) { auto& curve = s.track (held.track)->volumeCurve; curve.erase (curve.begin() + held.point); });
            held = {};
            return;
        }
        if (held.point < 0)
        {
            const double time = std::max (0.0, timeAt (e.position.x));
            gesture ("Automation", [&] (StudioProject& s) { s.track (held.track)->volumeCurve.push_back ({ time, curveDb (y, e.position.y) }); });
            const auto& curve = p.track (held.track)->volumeCurve;
            for (size_t i = 0; i < curve.size(); ++i)
                if (curve[i].time == time)
                    held.point = (int) i;
        }
        return;
    }
    if (held.clip != 0)
    {
        if (e.mods.isCommandDown() || e.mods.isShiftDown())
        {
            if (! layout.clips.erase (held.clip))
                layout.clips.insert (held.clip);
        }
        else if (! layout.clips.contains (held.clip))
            layout.clips = { held.clip };
        changed();
        if (e.mods.isPopupMenu())
        {
            const auto clip = held.clip;
            held = {};
            layout.clips.insert (clip);
            return showClipMenu (clip);
        }
        for (const auto& t : p.tracks)
            for (const auto& c : t.clips)
                if (held.grip == Grip::body ? layout.clips.contains (c.id) : c.id == held.clip)
                    original.push_back ({ c, t.id });
        copying = held.grip == Grip::body && e.mods.isAltDown();
        return;
    }
    if (e.mods.isPopupMenu())
    {
        const auto track = held.track;
        held = {};
        if (e.position.y >= (float) StudioLayout::kRulerHeight)
            showLaneMenu (track, timeAt (e.position.x));
        return;
    }
    if (held.grip == Grip::seek)
        return studio.seek (snapped (timeAt (e.position.x), e.mods));
    if (held.grip == Grip::none)
    {
        held.grip = Grip::marquee;
        marquee   = {};
        selectedBefore = e.mods.isCommandDown() || e.mods.isShiftDown() ? layout.clips : std::set<std::uint64_t> {};
        layout.clips   = selectedBefore;
        changed();
    }
}

void StudioTimeline::mouseDrag (const juce::MouseEvent& e)
{
    if (! moved && e.getDistanceFromDragStart() < 3)
        return;
    const bool starting = ! std::exchange (moved, true);
    const auto& p = studio.project();
    const double time = std::max (0.0, timeAt (e.position.x)), shift = e.getDistanceFromDragStartX() / layout.pixelsPerSecond;

    switch (held.grip)
    {
        case Grip::none: break;
        case Grip::seek: studio.seek (snapped (time, e.mods)); break;
        case Grip::loopStart:
            studio.adjust ([&] (StudioProject& s) { s.loopStart = std::min (snapped (time, e.mods), s.loopEnd - kShortestLoop); });
            break;
        case Grip::loopEnd:
            studio.adjust ([&] (StudioProject& s) { s.loopEnd = std::max (snapped (time, e.mods), s.loopStart + kShortestLoop); });
            break;
        case Grip::loop:
        {
            const double a = snapped (std::max (0.0, timeAt ((float) e.getMouseDownX())), e.mods), b = snapped (time, e.mods);
            if (std::abs (a - b) > kShortestLoop)
                studio.adjust ([&] (StudioProject& s) { s.loopStart = std::min (a, b); s.loopEnd = std::max (a, b); s.looping = true; });
            break;
        }
        case Grip::body:
        {
            if (original.empty())
                break;
            if (starting && copying) // Alt : on emporte des copies, les clips d'origine restent
                gesture ("Dupliquer", [&] (StudioProject& s)
                {
                    layout.clips.clear();
                    for (auto& [clip, track] : original)
                        if (const auto* fresh = s.addClip (track, clip))
                        {
                            held.clip = clip.id == held.clip ? fresh->id : held.clip;
                            clip.id = fresh->id;
                            layout.clips.insert (fresh->id);
                        }
                });
            // Le clip tenu se cale sur la grille, les autres gardent leur écart.
            const auto rank = [&p] (std::uint64_t track) { return (int) (std::find_if (p.tracks.begin(), p.tracks.end(), [track] (const auto& t) { return t.id == track; }) - p.tracks.begin()); };
            const auto lead = std::find_if (original.begin(), original.end(), [this] (const auto& o) { return o.first.id == held.clip; });
            if (lead == original.end())
                break;
            double by = snapped (std::max (0.0, lead->first.start + shift), e.mods) - lead->first.start;
            int lowest = kMaxStudioTracks, highest = 0;
            for (const auto& [clip, track] : original)
            {
                by      = std::max (by, -clip.start);
                lowest  = std::min (lowest, rank (track));
                highest = std::max (highest, rank (track));
            }
            const auto over = trackAt (e.position.y);
            const int down  = over == 0 ? 0 : juce::jlimit (-lowest, (int) p.tracks.size() - 1 - highest, rank (over) - rank (lead->second));
            gesture (copying ? "Dupliquer" : "Déplacer", [&] (StudioProject& s)
            {
                for (const auto& [clip, track] : original)
                    s.moveClip (clip.id, clip.start + by, s.tracks[(size_t) (rank (track) + down)].id);
            });
            break;
        }
        case Grip::trimStart:
        case Grip::trimEnd:
        case Grip::fadeIn:
        case Grip::fadeOut:
        {
            if (original.empty())
                break;
            const auto& from = original.front().first;
            const auto* media = studio.media (from.path);
            const double file = media != nullptr && media->isReady() ? media->audio->seconds() : from.offset + from.length;
            const bool fades = held.grip == Grip::fadeIn || held.grip == Grip::fadeOut;
            gesture (fades ? "Fondu" : "Rogner", [&] (StudioProject& s)
            {
                auto* c = s.clip (from.id);
                if (c == nullptr)
                    return;
                *c = from;
                if (held.grip == Grip::trimStart)    s.trimStart (from.id, snapped (from.start + shift, e.mods));
                else if (held.grip == Grip::trimEnd) s.trimEnd (from.id, snapped (from.end() + shift, e.mods), file);
                else if (held.grip == Grip::fadeIn)  c->fadeIn = juce::jlimit (0.0, from.length - from.fadeOut, from.fadeIn + shift);
                else                                 c->fadeOut = juce::jlimit (0.0, from.length - from.fadeIn, from.fadeOut - shift);
            });
            break;
        }
        case Grip::curve:
            for (const auto& row : rows())
                if (row.track->id == held.track && held.point >= 0 && held.point < (int) row.track->volumeCurve.size())
                {
                    const auto& curve = row.track->volumeCurve;
                    const auto i = (size_t) held.point;
                    const double low = i > 0 ? curve[i - 1].time : 0.0, high = i + 1 < curve.size() ? curve[i + 1].time : 1.0e6; // l'ordre des points ne change pas
                    const AutomationPoint point { juce::jlimit (low, high, time), curveDb (row.y, e.position.y) };
                    gesture ("Automation", [&] (StudioProject& s) { s.track (held.track)->volumeCurve[i] = point; });
                    break;
                }
            break;
        case Grip::marquee:
            marquee = juce::Rectangle<float> (e.mouseDownPosition, e.position);
            layout.clips = selectedBefore;
            for (const auto& row : rows())
                for (const auto& c : row.track->clips)
                    if (clipArea (c, row.y).intersects (marquee))
                        layout.clips.insert (c.id);
            changed();
            break;
    }
}

void StudioTimeline::mouseUp (const juce::MouseEvent& e)
{
    if (! moved && held.grip == Grip::marquee) // simple clic dans le vide : la tête de lecture y va
        studio.seek (snapped (timeAt (e.position.x), e.mods));
    if (! moved && held.grip == Grip::loop) // simple clic sur la bande : boucle en ou hors service
        studio.adjust ([] (StudioProject& s) { s.looping = ! s.looping; });
    if (! moved && held.grip == Grip::body && ! e.mods.isCommandDown() && ! e.mods.isShiftDown())
        layout.clips = { held.clip };
    held = {};
    changed();
}

void StudioTimeline::mouseDoubleClick (const juce::MouseEvent& e)
{
    // Sur un clip : la boucle prend ses limites, pour travailler ce passage.
    if (const auto* c = studio.project().clip (targetAt (e.position).clip))
        studio.adjust ([a = c->start, b = c->end()] (StudioProject& s) { s.loopStart = a; s.loopEnd = b; });
}

void StudioTimeline::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.mods.isCommandDown())
        return zoomAround (e.position.x, std::exp (2.0 * wheel.deltaY));
    const float sideways = e.mods.isShiftDown() ? wheel.deltaY : wheel.deltaX;
    layout.left = std::max (0.0, layout.left - sideways * 400.0 / layout.pixelsPerSecond);
    if (! e.mods.isShiftDown())
        layout.top = juce::jlimit (0, std::max (0, StudioLayout::totalHeight (studio.project()) - (getHeight() - StudioLayout::kRulerHeight)), layout.top - juce::roundToInt (wheel.deltaY * 260.0f));
    changed();
}

// --- Commandes ------------------------------------------------------------------------------
void StudioTimeline::split()
{
    const double at = studio.position();
    std::vector<std::uint64_t> targets;
    for (const auto& t : studio.project().tracks)
        for (const auto& c : t.clips)
            if ((layout.clips.empty() || layout.clips.contains (c.id)) && c.start < at && c.end() > at)
                targets.push_back (c.id);
    if (targets.empty())
        return;
    const bool select = ! layout.clips.empty();
    studio.edit ("Couper", [&] (StudioProject& p)
    {
        for (const auto id : targets)
            if (const auto right = p.splitClip (id, at); right != 0 && select)
            {
                layout.clips.erase (id); // la partie droite reste sélectionnée, prête à être déplacée ou supprimée
                layout.clips.insert (right);
            }
    });
    changed();
}

void StudioTimeline::duplicate()
{
    if (layout.clips.empty())
        return;
    double first = 1.0e9, last = 0.0;
    for (const auto id : layout.clips)
        if (const auto* c = studio.project().clip (id))
        {
            first = std::min (first, c->start);
            last  = std::max (last, c->end());
        }
    studio.edit ("Dupliquer", [&] (StudioProject& p)
    {
        const auto sources = std::exchange (layout.clips, {});
        for (const auto id : sources)
            if (const auto* c = p.clip (id))
            {
                auto fresh = *c;
                fresh.start += last - first;
                if (const auto* added = p.addClip (p.trackOf (id)->id, fresh))
                    layout.clips.insert (added->id);
            }
    });
    changed();
}

void StudioTimeline::removeSelected()
{
    if (layout.clips.empty())
        return;
    studio.edit ("Supprimer", [this] (StudioProject& p) { for (const auto id : layout.clips) p.removeClip (id); });
    layout.clips.clear();
    changed();
}

void StudioTimeline::copy()
{
    if (layout.clips.empty())
        return;
    clipboard.clear();
    const auto& tracks = studio.project().tracks;
    for (size_t t = 0; t < tracks.size(); ++t)
        for (const auto& c : tracks[t].clips)
            if (layout.clips.contains (c.id))
                clipboard.push_back ({ (int) t, c });
}

void StudioTimeline::paste()
{
    if (clipboard.empty() || studio.project().tracks.empty())
        return;
    double first = 1.0e9;
    for (const auto& [track, c] : clipboard)
        first = std::min (first, c.start);
    const double at = studio.position();
    studio.edit ("Coller", [&] (StudioProject& p)
    {
        layout.clips.clear();
        for (const auto& [track, c] : clipboard)
        {
            auto fresh = c;
            fresh.start += at - first;
            if (const auto* added = p.addClip (p.tracks[(size_t) std::min (track, (int) p.tracks.size() - 1)].id, fresh))
                layout.clips.insert (added->id);
        }
    });
    changed();
}

void StudioTimeline::selectAll()
{
    for (const auto& t : studio.project().tracks)
        for (const auto& c : t.clips)
            layout.clips.insert (c.id);
    changed();
}

void StudioTimeline::showClipMenu (std::uint64_t id)
{
    const auto* clip = studio.project().clip (id);
    if (clip == nullptr)
        return;
    const auto each = [this] (const char* what, std::function<void (StudioClip&)> change)
    {
        return [this, what, change]
        {
            studio.edit (what, [&] (StudioProject& p) { for (const auto c : layout.clips) if (auto* k = p.clip (c)) change (*k); });
        };
    };
    juce::PopupMenu gain;
    for (const float db : { 12.0f, 6.0f, 3.0f, 0.0f, -3.0f, -6.0f, -12.0f, -20.0f })
        gain.addItem (formatDb (db) + " dB", true, std::abs (clip->gainDb - db) < 0.05f, each ("Volume du clip", [db] (StudioClip& c) { c.gainDb = db; }));
    gain.addSeparator();
    gain.addItem (utf8 ("Normaliser à −1 dB"), each ("Normaliser", [this] (StudioClip& c)
    {
        if (const auto* m = studio.media (c.path); m != nullptr && m->isReady() && m->analysis.peak > 0.0f)
            c.gainDb = -1.0f - gainToDb (m->analysis.peak);
    }));

    juce::PopupMenu menu;
    menu.addItem (utf8 ("Couper à la tête de lecture   S"), [this] { split(); });
    menu.addItem ("Dupliquer   Ctrl+D", [this] { duplicate(); });
    menu.addItem ("Copier   Ctrl+C", [this] { copy(); });
    menu.addItem ("Supprimer   Suppr", [this] { removeSelected(); });
    menu.addSeparator();
    menu.addSubMenu ("Volume du clip", gain);
    menu.addItem (clip->mute ? utf8 ("Rétablir le son") : utf8 ("Rendre muet"), each ("Muet", [mute = ! clip->mute] (StudioClip& c) { c.mute = mute; }));
    menu.addItem (utf8 ("Fondu croisé"), layout.clips.size() == 2, false, [this, a = *layout.clips.begin(), b = *layout.clips.rbegin()]
    {
        studio.edit ("Fondu croisé", [a, b] (StudioProject& p) { p.crossfade (a, b); });
    });
    menu.addItem ("Retirer les fondus", each ("Fondu", [] (StudioClip& c) { c.fadeIn = c.fadeOut = 0.0; }));
    menu.addSeparator();
    menu.addItem (utf8 ("Montrer le fichier d'origine"), [path = clip->path] { juce::File (utf8 (path)).revealToUser(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void StudioTimeline::showLaneMenu (std::uint64_t track, double time)
{
    juce::PopupMenu menu;
    menu.addItem ("Importer des fichiers ici...", [this, track, time]
    {
        layout.track = track;
        studio.seek (layout.snapped (studio.project(), time));
        if (onImport)
            onImport();
    });
    menu.addItem (utf8 ("Coller à la tête de lecture   Ctrl+V"), ! clipboard.empty(), false, [this] { paste(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}
} // namespace c1202::ui
