#include "MediaUi.h"

namespace c1202::ui
{
juce::Colour channelTint (int channel) { return juce::Colour::fromHSV (std::fmod (0.55f + 0.38f * (float) channel, 1.0f), 0.42f, 0.78f, 1.0f); }
juce::Colour deckColour (int deck) { return deck == 0 ? juce::Colour (0xff42a8ff) : juce::Colour (0xffff8d3f); }
juce::Colour trackColour (int index) { return juce::Colour::fromHSV (std::fmod (0.56f + 0.382f * (float) index, 1.0f), 0.55f, 0.82f, 1.0f); }

juce::String formatTime (double seconds, int decimals)
{
    const double scale = std::pow (10.0, decimals);
    const auto total = (juce::int64) std::floor (std::max (0.0, seconds) * scale + 1.0e-6); // tronqué : 0:59.99 n'affiche jamais 0:60
    const auto whole = total / (juce::int64) scale;
    juce::String text;
    text << whole / 60 << ":" << juce::String (whole % 60).paddedLeft ('0', 2);
    if (decimals > 0)
        text << "." << juce::String (total % (juce::int64) scale).paddedLeft ('0', decimals);
    return text;
}

juce::String formatBpm (double bpm) { return bpm > 0.0 ? juce::String (bpm, 1) : juce::String ("---"); }

bool isInternalStrip (const ConsoleController& console, int strip) { return strip != kUnassigned && ! console.status().layout.strips[(size_t) strip]; }

juce::String internalStripNote (const ConsoleController& console)
{
    return utf8 (console.status().engineName) + utf8 (" n'a pas cette entrée : cette voie reste libre pour les platines et le studio");
}

juce::String destinationName (int destination)
{
    return destination == kUsbDestination ? juce::String ("USB / 2-TRACK") : "Voie " + juce::String (spec::kChannelNames[(size_t) destination]);
}

juce::String customName (const ConsoleController& console, int channel)
{
    const auto& name = console.state().channels[(size_t) channel].name;
    return name.empty() || utf8 (name) == "CH " + juce::String (spec::kChannelNames[(size_t) channel]) ? juce::String() : "  " + utf8 (name);
}

juce::PopupMenu destinationMenu (const ConsoleController& console, int current, std::function<void (int)> choose)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (utf8 ("Voie du mélangeur"));
    const auto& s = console.state();
    for (int d = 0; d < kNumDestinations; ++d)
    {
        const bool usb  = d == kUsbDestination;
        const bool open = (usb ? s.usbReturn.strip : s.channels[(size_t) d].strip) != kUnassigned;
        auto text = destinationName (d);
        if (! usb)
            text << customName (console, d);
        text << (! open ? utf8 ("   (sans entrée : muette)") : usb || spec::isStereoChannel (d) ? utf8 ("   stéréo") : juce::String ("   mono"));
        menu.addItem (text, true, d == current, [choose, d] { choose (d); });
    }
    return menu;
}

void drawWaveform (juce::Graphics& g, juce::Rectangle<float> area, const Media& media, WaveView view, float gain, juce::Colour tint)
{
    if (! media.isReady() || view.perPixel <= 0.0)
        return;
    const auto& bins = media.analysis.bins;
    const double binSeconds = AudioAnalysis::kBinSize / media.audio->sampleRate;
    const auto group = std::max<juce::int64> (1, (juce::int64) std::floor (view.perPixel / binSeconds));
    const double columnSeconds = binSeconds * (double) group;
    const auto columnWidth = (float) (columnSeconds / view.perPixel);

    const auto visible = area.getIntersection (g.getClipBounds().toFloat().expanded (1.0f, 0.0f));
    if (visible.isEmpty())
        return;
    const auto timeAt = [&] (float x) { return view.from + (double) (x - area.getX()) * view.perPixel; };
    const auto first = std::max<juce::int64> (0, (juce::int64) std::floor (timeAt (visible.getX()) / columnSeconds));
    const auto last  = std::min<juce::int64> (((juce::int64) bins.size() + group - 1) / group, (juce::int64) std::ceil (timeAt (visible.getRight()) / columnSeconds));
    const float middle = area.getCentreY(), half = area.getHeight() * 0.5f;

    const juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (visible.getSmallestIntegerContainer());
    juce::RectangleList<float> plain;
    if (! tint.isTransparent())
        plain.ensureStorageAllocated ((int) std::max<juce::int64> (0, last - first));
    for (auto column = first; column < last; ++column)
    {
        int low = 127, high = -127, bass = 0, medium = 0, treble = 0;
        for (auto i = column * group; i < std::min<juce::int64> ((juce::int64) bins.size(), (column + 1) * group); ++i)
        {
            const auto& b = bins[(size_t) i];
            low    = std::min (low, (int) b.low);
            high   = std::max (high, (int) b.high);
            bass   = std::max (bass, (int) b.bass);
            medium = std::max (medium, (int) b.medium);
            treble = std::max (treble, (int) b.treble);
        }
        const float x = area.getX() + (float) (((double) column * columnSeconds - view.from) / view.perPixel);
        const float top = middle - half * juce::jlimit (-1.0f, 1.0f, (float) high / 127.0f * gain), bottom = middle - half * juce::jlimit (-1.0f, 1.0f, (float) low / 127.0f * gain);
        const juce::Rectangle<float> bar (x, top - 0.5f, columnWidth + 0.05f, std::max (1.0f, bottom - top + 1.0f));
        if (! tint.isTransparent())
        {
            plain.addWithoutMerging (bar);
            continue;
        }
        // Grave rouge, médium vert, aigu bleu, poussés vers le blanc quand tout est présent.
        const int strongest = std::max ({ bass, medium, treble, 1 });
        const auto part = [strongest] (int v) { return (juce::uint8) (55 + 200 * v / strongest); };
        g.setColour (juce::Colour (part (bass), part (medium), part (treble)));
        g.fillRect (bar);
    }
    if (! tint.isTransparent())
    {
        g.setColour (tint);
        g.fillRectList (plain);
    }
}

// --- Icônes ---------------------------------------------------------------------------------
IconButton::IconButton (Icon i, const juce::String& description, juce::Colour onColour) : juce::Button (description), icon (i), tint (onColour)
{
    setTooltip (description);
}

void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const bool on = getToggleState();
    getLookAndFeel().drawButtonBackground (g, *this, on ? tint : juce::Colour (0xff3e434a), over, down);
    const auto box = getLocalBounds().toFloat();
    const float s  = std::min (box.getWidth(), box.getHeight()) * 0.46f;
    const auto a   = juce::Rectangle<float> (s, s).withCentre (box.getCentre());
    const float x = a.getX(), y = a.getY(), r = a.getRight(), b = a.getBottom(), cx = a.getCentreX(), cy = a.getCentreY(), pen = std::max (1.4f, s * 0.13f);
    g.setColour ((on ? juce::Colour (0xff101214) : icon == Icon::record ? colour::ledRed : colour::silkscreen).withMultipliedAlpha (isEnabled() ? 1.0f : 0.35f));

    juce::Path p;
    const auto stroke = [&] { g.strokePath (p, juce::PathStrokeType (pen, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)); };
    const auto arc = [&] (float from, float to) { p.addCentredArc (cx, cy, s * 0.45f, s * 0.45f, 0.0f, from, to, true); };
    const auto arrowHead = [&] (float angle, float direction) // au bout d'un arc
    {
        const auto tip = juce::Point<float> (cx, cy).getPointOnCircumference (s * 0.45f, angle);
        juce::Path head;
        head.addTriangle (0.0f, -s * 0.26f, 0.0f, s * 0.26f, s * 0.34f, 0.0f);
        head.applyTransform (juce::AffineTransform::rotation (angle + (direction > 0 ? 0.0f : juce::MathConstants<float>::pi)).translated (tip));
        g.fillPath (head);
    };
    switch (icon)
    {
        case Icon::play:    p.addTriangle (x + s * 0.12f, y, x + s * 0.12f, b, r, cy); g.fillPath (p); break;
        case Icon::stop:    g.fillRect (a.reduced (s * 0.06f)); break;
        case Icon::record:  g.fillEllipse (a); break;
        case Icon::toStart: p.addTriangle (r, y, r, b, x + s * 0.2f, cy); p.addRectangle (x, y, s * 0.16f, s); g.fillPath (p); break;
        case Icon::loop:    arc (0.6f, 5.6f); stroke(); arrowHead (5.6f, 1.0f); break;
        case Icon::undo:    arc (-1.2f, 2.4f); stroke(); arrowHead (-1.2f, -1.0f); break;
        case Icon::redo:    arc (-2.4f, 1.2f); stroke(); arrowHead (1.2f, 1.0f); break;
        case Icon::metronome:
            p.startNewSubPath (x + s * 0.12f, b);
            p.lineTo (x + s * 0.34f, y);
            p.lineTo (r - s * 0.34f, y);
            p.lineTo (r - s * 0.12f, b);
            p.closeSubPath();
            p.startNewSubPath (cx, b - s * 0.18f);
            p.lineTo (r, y + s * 0.18f);
            stroke();
            break;
        case Icon::zoomIn:
        case Icon::zoomOut:
            p.startNewSubPath (x + s * 0.1f, cy);
            p.lineTo (r - s * 0.1f, cy);
            if (icon == Icon::zoomIn)
            {
                p.startNewSubPath (cx, y + s * 0.1f);
                p.lineTo (cx, b - s * 0.1f);
            }
            stroke();
            break;
        case Icon::folder:
            p.startNewSubPath (x, y + s * 0.15f);
            p.lineTo (x + s * 0.4f, y + s * 0.15f);
            p.lineTo (x + s * 0.52f, y + s * 0.32f);
            p.lineTo (r, y + s * 0.32f);
            p.lineTo (r, b - s * 0.08f);
            p.lineTo (x, b - s * 0.08f);
            p.closeSubPath();
            stroke();
            break;
        case Icon::eject:
            p.addTriangle (x, cy + s * 0.14f, r, cy + s * 0.14f, cx, y);
            p.addRectangle (x, b - s * 0.18f, s, s * 0.18f);
            g.fillPath (p);
            break;
        case Icon::snap: // aimant
            p.startNewSubPath (x + s * 0.12f, y);
            p.lineTo (x + s * 0.12f, cy);
            p.addArc (x + s * 0.12f, cy - s * 0.38f, s * 0.76f, s * 0.8f, juce::MathConstants<float>::pi * 1.5f, juce::MathConstants<float>::halfPi, false);
            p.lineTo (r - s * 0.12f, y);
            g.strokePath (p, juce::PathStrokeType (pen * 1.9f));
            break;
        case Icon::scissors:
            p.startNewSubPath (x + s * 0.1f, y);
            p.lineTo (r - s * 0.25f, b - s * 0.3f);
            p.startNewSubPath (r - s * 0.1f, y);
            p.lineTo (x + s * 0.25f, b - s * 0.3f);
            p.addEllipse (x, b - s * 0.36f, s * 0.36f, s * 0.36f);
            p.addEllipse (r - s * 0.36f, b - s * 0.36f, s * 0.36f, s * 0.36f);
            stroke();
            break;
        case Icon::chevronUp:
        case Icon::chevronDown:
        {
            const float tip = icon == Icon::chevronUp ? y + s * 0.3f : b - s * 0.3f, foot = icon == Icon::chevronUp ? b - s * 0.3f : y + s * 0.3f;
            p.startNewSubPath (x + s * 0.1f, foot);
            p.lineTo (cx, tip);
            p.lineTo (r - s * 0.1f, foot);
            stroke();
            break;
        }
    }
}
} // namespace c1202::ui
