#include "DjView.h"

#include "LatencyPanel.h"
#include "core/dsp/MultiFx.h"
#include "host/AudioFiles.h"

namespace c1202::ui
{
namespace
{
constexpr double kPi = juce::MathConstants<double>::pi;
constexpr double kSecondsPerTurn = 60.0 / (100.0 / 3.0); // 33 tours un tiers
constexpr double kMinZoom = 0.0012, kMaxZoom = 0.03;

const std::array<juce::Colour, kNumHotCues> kCueColours {
    juce::Colour (0xffff5252), juce::Colour (0xffffa033), juce::Colour (0xfff5d442), juce::Colour (0xff58d364),
    juce::Colour (0xff3fd0c9), juce::Colour (0xff4a9dff), juce::Colour (0xffa87bff), juce::Colour (0xffff74c8)
};

// Coupure franche en bas de course, tout doux près du centre.
ValueControl::Range eqRange()
{
    constexpr float low = DjController::kEqKillDb, high = DjController::kEqMaxDb;
    return { [] (float p) { return p < 0.5f ? low * std::pow (1.0f - 2.0f * p, 1.6f) : high * (2.0f * p - 1.0f); },
             [] (float v) { return v < 0.0f ? 0.5f * (1.0f - std::pow (std::min (1.0f, v / low), 1.0f / 1.6f)) : 0.5f + 0.5f * v / high; },
             [] (float v) { return v <= low + 0.05f ? utf8 ("coupé") : formatDb (v, -1000.0f) + " dB"; }, 0.0f };
}

ValueControl::Range filterRange()
{
    auto r = ValueControl::linear (-1.0f, 1.0f, 0.0f, {});
    r.fromPosition = [] (float p) { const float v = 2.0f * p - 1.0f; return std::abs (v) < 0.03f ? 0.0f : v; }; // le centre s'attrape facilement
    r.text = [] (float v)
    {
        const int amount = juce::roundToInt (std::abs (v) * 100.0f);
        return amount == 0 ? juce::String ("neutre") : (v < 0 ? "passe-bas " : "passe-haut ") + juce::String (amount) + " %";
    };
    r.fromTyped = [] (float v) { return v / 100.0f; };
    return r;
}

juce::String beatsText (double beats) { return beats >= 1.0 ? juce::String (juce::roundToInt (beats)) : "1/" + juce::String (juce::roundToInt (1.0 / beats)); }

// Curseur de tempo d'une platine : vers le bas, ça accélère. Valeur en %.
class TempoFader final : public ValueControl
{
public:
    TempoFader (const juce::String& name, const double& deckRange)
        : ValueControl (name, { [&deckRange] (float p) { return (float) (deckRange * 100.0) * (1.0f - 2.0f * p); },
                                [&deckRange] (float v) { return juce::jlimit (0.0f, 1.0f, 0.5f - 0.5f * v / (float) (deckRange * 100.0)); },
                                [] (float v) { return (v > 0 ? "+" : "") + juce::String (v, 2) + " %"; }, 0.0f })
    {
        setSliderStyle (juce::Slider::LinearVertical);
        setSliderSnapsToMousePosition (false);
        setColour (juce::Slider::thumbColourId, juce::Colour (0xffd5d8dc));
        setMouseDragSensitivity (400);
    }
    void paint (juce::Graphics& g) override
    {
        const float top = getPositionOfValue (1.0), bottom = getPositionOfValue (0.0), centre = (float) getWidth() * 0.5f;
        for (int i = 0; i <= 8; ++i)
        {
            const float y = top + (bottom - top) * (float) i / 8.0f, half = i == 4 ? 17.0f : i % 4 == 0 ? 14.0f : 10.0f;
            g.setColour (i == 4 ? colour::ledGreen : colour::dim.withAlpha (0.7f));
            g.fillRect (centre - half, y - 0.5f, 2.0f * half, i == 4 ? 1.6f : 1.0f);
        }
        Slider::paint (g);
    }
};
} // namespace

// --- Forme d'onde qui défile ----------------------------------------------------------------
class DjView::WaveStrip final : public juce::Component, public juce::DragAndDropTarget, public juce::FileDragAndDropTarget
{
public:
    WaveStrip (DjView& v, int d) : view (v), dj (v.dj), index (d)
    {
        setOpaque (true);
        setTitle ("Forme d'onde, platine " + juce::String (d == 0 ? "A" : "B"));
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& deck = dj.deck (index);
        const auto area  = getLocalBounds().toFloat();
        g.fillAll (juce::Colour (0xff0d0f11));
        const float centre = std::floor (area.getWidth() * 0.5f);
        if (! deck.isLoaded())
        {
            g.setColour (deckColour (index).withAlpha (0.16f));
            g.setFont (font (area.getHeight() * 0.7f, true));
            g.drawText (index == 0 ? "A" : "B", area.withTrimmedLeft (24.0f), juce::Justification::centredLeft);
            g.setColour (colour::dim);
            g.setFont (font (13.0f));
            const auto text = deck.next != nullptr ? utf8 ("Lecture du fichier et recherche du tempo...") : ! deck.error.empty() ? utf8 (deck.error) : utf8 ("Déposez un morceau ici, ou choisissez-le dans la liste du bas");
            g.drawText (text, area, juce::Justification::centred);
            return outline (g, area);
        }

        const double position = dj.position (index), perPixel = secondsPerPixel();
        const auto xFor = [&] (double seconds) { return centre + (float) ((seconds - position) / perPixel); };

        if (deck.looping)
        {
            g.setColour (colour::ledGreen.withAlpha (0.20f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (deck.loop[0]), 0.0f, xFor (deck.loop[1]), area.getBottom()));
        }
        drawWaveform (g, area.reduced (0.0f, 8.0f), *deck.media, { position - centre * perPixel, perPixel }, dbToGain (deck.trimDb), {});

        // Grille des temps ; un trait appuyé tous les quatre.
        if (deck.info.bpm > 0.0)
        {
            const double beat = 60.0 / deck.info.bpm;
            const auto first = (juce::int64) std::ceil ((position - centre * perPixel - deck.info.firstBeat) / beat), last = (juce::int64) std::floor ((position + (area.getWidth() - centre) * perPixel - deck.info.firstBeat) / beat);
            for (auto b = first; b <= last; ++b)
            {
                const bool bar = ((b % 4) + 4) % 4 == 0;
                const float x = xFor (deck.info.firstBeat + (double) b * beat), h = bar ? 9.0f : 5.0f;
                g.setColour (bar ? juce::Colours::white : juce::Colours::white.withAlpha (0.6f));
                g.fillRect (x - 0.5f, 0.0f, bar ? 1.6f : 1.0f, h);
                g.fillRect (x - 0.5f, area.getBottom() - h, bar ? 1.6f : 1.0f, h);
                g.setColour (juce::Colours::white.withAlpha (bar ? 0.22f : 0.10f));
                g.fillRect (x - 0.5f, h, 1.0f, area.getHeight() - 2.0f * h);
            }
        }
        for (size_t c = 0; c < deck.info.hotCues.size(); ++c)
            if (const auto& cue = deck.info.hotCues[c])
                marker (g, xFor (*cue), kCueColours[c], juce::String ((int) c + 1));
        marker (g, xFor (deck.info.cue), colour::ledYellow, "CUE");
        g.setColour (colour::ledRed);
        g.fillRect (centre - 1.0f, 0.0f, 2.0f, area.getHeight());
        if (deck.playing)
            if (const auto reason = view.console.silenceReason (deck.destination); ! reason.empty()) // le morceau défile, mais rien ne s'entend
            {
                const auto banner = area.withSizeKeepingCentre (std::min (area.getWidth() - 20.0f, 640.0f), 24.0f);
                g.setColour (juce::Colour (0xf0a02a22));
                g.fillRoundedRectangle (banner, 4.0f);
                g.setColour (juce::Colours::white);
                g.setFont (font (14.0f, true));
                g.drawFittedText (utf8 ("On n'entend pas cette platine : ") + utf8 (reason), banner.reduced (8.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.7f);
            }
        outline (g, area);
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        grabbedAt = dj.position (index);
        dj.touch (index);
    }
    void mouseDrag (const juce::MouseEvent& e) override { dj.drag (index, grabbedAt - e.getDistanceFromDragStartX() * secondsPerPixel()); }
    void mouseUp (const juce::MouseEvent&) override { dj.release (index); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        view.zoom = juce::jlimit (kMinZoom, kMaxZoom, view.zoom * std::exp (-1.6 * wheel.deltaY));
    }

    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.isString(); }
    void itemDragEnter (const SourceDetails&) override { setHovered (true); }
    void itemDragExit (const SourceDetails&) override { setHovered (false); }
    void itemDropped (const SourceDetails& d) override { setHovered (false); view.load (index, juce::File (d.description.toString())); }
    bool isInterestedInFileDrag (const juce::StringArray& files) override { return audiofiles::canRead (juce::File (files[0])); }
    void fileDragEnter (const juce::StringArray&, int, int) override { setHovered (true); }
    void fileDragExit (const juce::StringArray&) override { setHovered (false); }
    void filesDropped (const juce::StringArray& files, int, int) override { setHovered (false); view.load (index, juce::File (files[0])); }

private:
    // À l'écran, les deux morceaux avancent à la vitesse entendue : calés, leurs temps se font face.
    double secondsPerPixel() const { return view.zoom * dj.deck (index).tempo; }
    void setHovered (bool h) { hovered = h; repaint(); }
    void outline (juce::Graphics& g, juce::Rectangle<float> area)
    {
        g.setColour (deckColour (index));
        g.fillRect (area.withWidth (4.0f));
        if (hovered)
            g.drawRect (area, 3.0f);
    }
    void marker (juce::Graphics& g, float x, juce::Colour c, const juce::String& text)
    {
        if (x < -40.0f || x > (float) getWidth() + 40.0f)
            return;
        g.setColour (c);
        g.fillRect (x - 1.0f, 0.0f, 2.0f, (float) getHeight());
        const juce::Rectangle<float> flag (x, 0.0f, text.length() > 1 ? 28.0f : 15.0f, 13.0f);
        g.fillRect (flag);
        g.setColour (juce::Colours::black);
        g.setFont (font (10.5f, true));
        g.drawText (text, flag, juce::Justification::centred);
    }

    DjView& view;
    DjController& dj;
    const int index;
    double grabbedAt = 0.0;
    bool hovered = false;
};

// --- Morceau entier -------------------------------------------------------------------------
class DjView::Overview final : public juce::Component
{
public:
    Overview (DjController& d, int i) : dj (d), index (i)
    {
        setTitle ("Morceau entier");
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }
    void refresh()
    {
        const auto& deck = dj.deck (index);
        const Look now { deck.media.get(), deck.info, deck.looping ? deck.loop : std::array<double, 2> {} };
        const float x = deck.isLoaded() ? xFor (dj.position (index)) : -10.0f;
        if (now != look)
        {
            look = now;
            repaint();
        }
        else if (std::abs (x - playhead) > 0.25f) // seule la tête de lecture a bougé
            for (const float at : { x, playhead })
                repaint (juce::Rectangle<float> (at - 4.0f, 0.0f, 8.0f, (float) getHeight()).getSmallestIntegerContainer());
        playhead = x;
    }
    void paint (juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        g.fillAll (juce::Colour (0xff0d0f11));
        const auto& deck = dj.deck (index);
        if (! deck.isLoaded())
            return;
        const double perPixel = std::max (1.0e-6, deck.length() / (double) area.getWidth());
        drawWaveform (g, area.reduced (0.0f, 2.0f), *deck.media, { 0.0, perPixel }, dbToGain (deck.trimDb), {});
        g.setColour (juce::Colours::black.withAlpha (0.55f)); // déjà joué
        g.fillRect (area.withWidth (playhead));
        if (deck.looping)
        {
            g.setColour (colour::ledGreen.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (deck.loop[0]), 0.0f, std::max (xFor (deck.loop[0]) + 2.0f, xFor (deck.loop[1])), area.getBottom()));
        }
        for (size_t c = 0; c < deck.info.hotCues.size(); ++c)
            if (const auto& cue = deck.info.hotCues[c])
            {
                g.setColour (kCueColours[c]);
                g.fillRect (xFor (*cue) - 1.0f, 0.0f, 2.5f, area.getHeight());
            }
        g.setColour (colour::ledYellow);
        g.fillRect (xFor (deck.info.cue) - 1.0f, area.getHeight() * 0.6f, 2.5f, area.getHeight() * 0.4f);
        g.setColour (juce::Colours::white);
        g.fillRect (playhead - 1.0f, 0.0f, 2.0f, area.getHeight());
    }
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent& e) override { dj.seek (index, dj.deck (index).length() * juce::jlimit (0.0f, 1.0f, e.position.x / (float) getWidth())); }

private:
    struct Look
    {
        const Media* media = nullptr;
        DjTrackInfo info;
        std::array<double, 2> loop {};
        bool operator== (const Look&) const = default;
    };
    float xFor (double seconds) const { return (float) (seconds / std::max (0.001, dj.deck (index).length())) * (float) getWidth(); }

    DjController& dj;
    const int index;
    Look look;
    float playhead = 0.0f;
};

// --- Plateau --------------------------------------------------------------------------------
class DjView::Jog final : public juce::Component, public juce::SettableTooltipClient
{
public:
    Jog (DjController& d, int i) : dj (d), index (i)
    {
        setTitle ("Plateau");
        setTooltip (utf8 ("Au centre : tourner fait scratcher. Sur le bord : pousser ou freiner un peu le morceau pour recaler les temps."));
    }
    void refresh()
    {
        const double p = dj.position (index);
        if (p != shown || dj.deck (index).playing != wasPlaying)
        {
            shown = p;
            wasPlaying = dj.deck (index).playing;
            repaint();
        }
    }
    void paint (juce::Graphics& g) override
    {
        const auto disc = getDisc();
        const auto c    = disc.getCentre();
        const float r   = disc.getWidth() * 0.5f;
        const auto& deck = dj.deck (index);
        const auto tint = deckColour (index);
        g.setColour (juce::Colour (0xff0c0d0f));
        g.fillEllipse (disc);
        g.setGradientFill ({ juce::Colour (0xff50555d), c.x, disc.getY(), juce::Colour (0xff23262a), c.x, disc.getBottom(), false });
        g.fillEllipse (disc.reduced (1.5f));
        const auto platter = disc.reduced (r * kRing);
        g.setColour (juce::Colour (0xff121417));
        g.fillEllipse (platter);
        g.setColour (juce::Colours::white.withAlpha (0.045f));
        for (float k = 0.95f; k > 0.45f; k -= 0.07f) // sillons
            g.drawEllipse (platter.withSizeKeepingCentre (platter.getWidth() * k, platter.getHeight() * k), 1.0f);

        const auto angle = (float) std::fmod (shown / kSecondsPerTurn * 2.0 * kPi, 2.0 * kPi);
        for (int i = 0; i < 24; ++i) // crans du bord
        {
            const float a = angle + (float) (i * kPi / 12.0);
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.drawLine ({ c.getPointOnCircumference (r * 0.88f, a), c.getPointOnCircumference (r * 0.97f, a) }, 1.6f);
        }
        const auto label = disc.withSizeKeepingCentre (r * 0.72f, r * 0.72f);
        g.setColour (tint.withMultipliedBrightness (deck.isLoaded() ? 0.85f : 0.35f));
        g.fillEllipse (label);
        g.setColour (juce::Colours::white.withAlpha (deck.isLoaded() ? 1.0f : 0.3f));
        g.drawLine ({ c.getPointOnCircumference (r * 0.36f, angle), c.getPointOnCircumference (r * 0.80f, angle) }, std::max (2.5f, r * 0.045f));
        // Avancement dans le morceau, autour du plateau.
        if (deck.isLoaded())
        {
            juce::Path progress;
            progress.addCentredArc (c.x, c.y, r * 0.815f, r * 0.815f, 0.0f, 0.0f, (float) (2.0 * kPi * shown / std::max (0.001, deck.length())), true);
            g.setColour (tint);
            g.strokePath (progress, juce::PathStrokeType (std::max (2.0f, r * 0.03f)));
        }
        g.setColour (juce::Colours::black);
        g.setFont (font (r * 0.42f, true));
        g.drawText (index == 0 ? "A" : "B", label, juce::Justification::centred);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! dj.deck (index).isLoaded())
            return;
        const auto centre = getDisc().getCentre();
        bending   = e.position.getDistanceFrom (centre) > getDisc().getWidth() * 0.5f * (1.0f - kRing) && dj.deck (index).playing;
        lastAngle = centre.getAngleToPoint (e.position);
        turned    = 0.0;
        grabbedAt = dj.position (index);
        held      = true;
        if (! bending)
            dj.touch (index);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! held)
            return;
        const float a = getDisc().getCentre().getAngleToPoint (e.position);
        turned += std::remainder ((double) (a - lastAngle), 2.0 * kPi);
        lastAngle = a;
        if (bending)
            dj.setNudge (index, juce::jlimit (-0.12, 0.12, turned * 0.12));
        else
            dj.drag (index, grabbedAt + turned / (2.0 * kPi) * kSecondsPerTurn);
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (! std::exchange (held, false))
            return;
        if (bending)
            dj.setNudge (index, 0.0);
        else
            dj.release (index);
    }

private:
    static constexpr float kRing = 0.15f; // part du rayon occupée par le bord
    juce::Rectangle<float> getDisc() const
    {
        const float size = (float) std::min (getWidth(), getHeight()) - 2.0f;
        return getLocalBounds().toFloat().withSizeKeepingCentre (size, size);
    }
    DjController& dj;
    const int index;
    double shown = -1.0, turned = 0.0, grabbedAt = 0.0;
    float lastAngle = 0.0f;
    bool wasPlaying = false, bending = false, held = false;
};

// --- Une platine ----------------------------------------------------------------------------
class DjView::DeckPanel final : public juce::Component, public juce::DragAndDropTarget
{
public:
    DeckPanel (DjView& v, int d)
        : view (v), dj (v.dj), index (d), overview (dj, d), jog (dj, d),
          tempo ("Tempo " + letter(), dj.deck (d).tempoRange),
          cue ("CUE", utf8 ("En lecture : revient au repère et s'arrête. À l'arrêt : pose le repère, puis l'écoute tant que vous tenez le bouton."), colour::ledYellow),
          play ("PLAY", utf8 ("Lecture / arrêt"), colour::ledGreen),
          sync ("SYNC", utf8 ("Prend le tempo de l'autre platine et cale les temps dessus"), colour::ledBlue),
          fxOn ("EFFET", "Allumer l'effet de cette platine", colour::ledYellow),
          fxAmount ("DOSE", "Effet " + letter() + utf8 (" : dose"), ValueControl::percent(), colour::knobFx),
          fxParameter (utf8 ("RÉGL."), "Effet " + letter() + utf8 (" : durée, taille ou vitesse"), ValueControl::percent(), colour::knobMaster)
    {
        title.setFont (font (16.0f, true));
        title.setMinimumHorizontalScale (0.7f);
        for (auto* b : { &bpm, &range, &output, &fxChoice })
            b->setColour (juce::TextButton::buttonColourId, colour::section);
        bpm.setTooltip (utf8 ("Tempo entendu. Cliquer pour le corriger ou le battre au doigt."));
        bpm.onClick = [this] { showBpmMenu(); };
        range.setTooltip ("Course du curseur de tempo");
        range.onClick = [this]
        {
            juce::PopupMenu menu;
            for (const double r : { 0.08, 0.16, 0.5 })
                menu.addItem (utf8 ("± ") + juce::String (juce::roundToInt (r * 100.0)) + " %", true, std::abs (dj.deck (index).tempoRange - r) < 0.001, [this, r] { dj.setTempoRange (index, r); });
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (range));
        };
        output.onClick = [this]
        {
            destinationMenu (view.console, dj.deck (index).destination, [this] (int to) { dj.edit (index, [to] (DjDeck& k) { k.destination = to; }); })
                .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (output));
        };
        eject.onClick = [this] { dj.eject (index); };
        reset.setTooltip (utf8 ("Vitesse par rapport à l'original ; cliquer pour y revenir"));
        reset.onClick = [this] { dj.setTempo (index, 1.0); };
        tempo.onEdit = [this] (float percent) { dj.setTempo (index, 1.0 + percent / 100.0); };

        play.setClickingTogglesState (false);
        cue.setClickingTogglesState (false);
        sync.setClickingTogglesState (false);
        play.setTriggeredOnMouseDown (true); // un départ se joue au temps près
        play.onClick = [this] { dj.togglePlay (index); };
        sync.onClick = [this] { dj.toggleSync (index); };
        cue.onStateChange = [this]
        {
            if (cue.isDown() != cueHeld)
            {
                cueHeld = cue.isDown();
                cueHeld ? dj.cueDown (index) : dj.cueUp (index);
            }
        };
        for (int c = 0; c < kNumHotCues; ++c)
        {
            auto& pad = pads[(size_t) c];
            pad.setButtonText (juce::String (c + 1));
            pad.setTooltip (utf8 ("Repère ") + juce::String (c + 1) + utf8 (" : pose, puis rejoint. Clic droit : effacer."));
            pad.setTriggeredOnMouseDown (true);
            pad.onClick = [this, c]
            {
                if (juce::ModifierKeys::currentModifiers.isPopupMenu() || juce::ModifierKeys::currentModifiers.isShiftDown())
                    dj.clearHotCue (index, c);
                else
                    dj.hotCue (index, c);
            };
            addAndMakeVisible (pad);
        }
        const auto button = [this] (juce::TextButton& b, const juce::String& text, const juce::String& tip, std::function<void()> action)
        {
            b.setButtonText (text);
            b.setTooltip (tip);
            b.setTriggeredOnMouseDown (true);
            b.onClick = std::move (action);
            addAndMakeVisible (b);
        };
        button (loopIn, "IN", utf8 ("Début de boucle, calé sur le temps"), [this] { dj.loopIn (index); });
        button (loopOut, "OUT", utf8 ("Fin de boucle : la boucle démarre"), [this] { dj.loopOut (index); });
        button (half, utf8 ("÷2"), "Boucle deux fois plus courte", [this] { dj.resizeLoop (index, 0.5); });
        button (twice, utf8 ("×2"), "Boucle deux fois plus longue", [this] { dj.resizeLoop (index, 2.0); });
        button (back, utf8 ("−4"), "Reculer de quatre temps", [this] { dj.beatJump (index, -4.0); });
        button (forward, "+4", "Avancer de quatre temps", [this] { dj.beatJump (index, 4.0); });
        loop.setTooltip ("Boucle de cette longueur, en temps ; un second clic en sort");
        loop.setTriggeredOnMouseDown (true);
        loop.onClick = [this] { dj.deck (index).looping ? dj.endLoop (index) : dj.toggleBeatLoop (index, dj.deck (index).loopBeats); };

        fxOn.onEdit = [this] (bool on) { dj.edit (index, [on] (DjDeck& k) { k.effectOn = on; }); };
        fxAmount.knob.onEdit = [this] (float amount) { dj.edit (index, [amount] (DjDeck& k) { k.effectWet = amount; }); };
        fxParameter.knob.onEdit = [this] (float amount) { dj.edit (index, [amount] (DjDeck& k) { k.effectParameter = amount; }); };
        fxChoice.onClick = [this]
        {
            juce::PopupMenu menu;
            for (int p = 0; p < spec::kNumPrograms; ++p)
                menu.addItem (spec::kProgramNames[(size_t) p], true, dj.deck (index).effect == p, [this, p] { dj.edit (index, [p] (DjDeck& k) { k.effect = p; }); });
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (fxChoice));
        };
        for (auto* child : std::initializer_list<juce::Component*> { &title, &bpm, &output, &eject, &overview, &jog, &tempo, &range, &reset, &cue, &play, &sync, &loop, &fxOn, &fxChoice, &fxAmount, &fxParameter })
            addAndMakeVisible (child);
    }

    void refresh()
    {
        const auto& deck = dj.deck (index);
        overview.refresh();
        jog.refresh();
        title.setText (deck.isLoaded() ? juce::File (utf8 (deck.path)).getFileNameWithoutExtension() : utf8 ("Platine vide"), juce::dontSendNotification);
        title.setAlpha (deck.isLoaded() ? 1.0f : 0.5f);
        title.setTooltip (utf8 (deck.path));
        const auto label = [] (juce::Button& b, const juce::String& text) { if (b.getButtonText() != text) b.setButtonText (text); };
        label (bpm, formatBpm (dj.bpm (index)) + utf8 (" BPM ▾"));
        label (output, utf8 ("→ ") + destinationName (deck.destination) + utf8 (" ▾"));
        const auto reason = deck.playing ? view.console.silenceReason (deck.destination) : std::string();
        const auto shade  = reason.empty() ? colour::section : juce::Colour (0xffa02a22);
        if (output.findColour (juce::TextButton::buttonColourId) != shade)
            output.setColour (juce::TextButton::buttonColourId, shade);
        output.setTooltip (reason.empty() ? utf8 ("Voie du mélangeur où entre cette platine") : utf8 ("On n'entend pas cette platine : ") + utf8 (reason));
        label (range, utf8 ("±") + juce::String (juce::roundToInt (deck.tempoRange * 100.0)) + utf8 (" ▾"));
        label (fxChoice, juce::String (spec::kProgramNames[(size_t) deck.effect]) + utf8 (" ▾"));
        const double percent = (deck.tempo - 1.0) * 100.0;
        label (reset, std::abs (percent) < 0.05 ? juce::String ("0 %") : (percent > 0.0 ? juce::String ("+") : utf8 ("−")) + juce::String (std::abs (percent), 1) + " %");
        label (loop, "BOUCLE " + beatsText (deck.loopBeats));
        loop.setToggleState (deck.looping, juce::dontSendNotification);
        eject.setEnabled (deck.isLoaded() && ! deck.playing);
        tempo.setCurrent ((float) ((deck.tempo - 1.0) * 100.0));
        play.setCurrent (deck.playing);
        cue.setCurrent (deck.isLoaded() && ! deck.playing && std::abs (dj.position (index) - deck.info.cue) < 0.02);
        sync.setCurrent (deck.sync);
        for (auto* b : std::initializer_list<juce::Component*> { &cue, &play, &loopIn, &loopOut, &loop, &back, &forward })
            b->setEnabled (deck.isLoaded());
        loopOut.setEnabled (deck.loopIn.has_value());
        const auto& other = dj.deck (1 - index);
        sync.setEnabled (deck.sync || (deck.info.bpm > 0.0 && other.info.bpm > 0.0));
        for (size_t c = 0; c < pads.size(); ++c)
        {
            const auto tint = deck.info.hotCues[c] ? kCueColours[c] : juce::Colour (0xff3e434a);
            if (pads[c].findColour (juce::TextButton::buttonColourId) != tint)
            {
                pads[c].setColour (juce::TextButton::buttonColourId, tint);
                pads[c].setColour (juce::TextButton::textColourOffId, deck.info.hotCues[c] ? juce::Colours::black : colour::silkscreen);
            }
            pads[c].setEnabled (deck.isLoaded());
        }
        fxOn.setCurrent (deck.effectOn);
        fxAmount.knob.setCurrent (deck.effectWet);
        fxParameter.knob.setCurrent (deck.effectParameter);

        const double remaining = deck.isLoaded() ? (deck.length() - dj.position (index)) / std::max (0.01, deck.tempo) : 0.0;
        const auto text = deck.isLoaded() ? formatTime (dj.position (index)) + utf8 ("   −") + formatTime (remaining) : juce::String();
        const bool ending = deck.playing && remaining < 30.0; // bientôt la fin : à voir de loin
        if (text != clock || ending != isEnding)
        {
            clock    = text;
            isEnding = ending;
            repaint (clockArea);
        }
        if (! deck.error.empty() && deck.error != lastError)
            repaint();
        lastError = deck.error;
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (8, 6);
        const bool left = index == 0;
        const auto outer = [left] (juce::Rectangle<int>& r, int w) { return left ? r.removeFromLeft (w) : r.removeFromRight (w); }; // côté bord de table
        const auto inner = [left] (juce::Rectangle<int>& r, int w) { return left ? r.removeFromRight (w) : r.removeFromLeft (w); };

        auto header = area.removeFromTop (24);
        eject.setBounds (header.removeFromRight (28).reduced (1));
        title.setBounds (header);
        auto info = area.removeFromTop (24);
        bpm.setBounds (info.removeFromLeft (92).reduced (1));
        output.setBounds (info.removeFromRight (124).reduced (1));
        clockArea = info;
        area.removeFromTop (3);
        overview.setBounds (area.removeFromTop (34));
        area.removeFromTop (6);

        auto transport = area.removeFromBottom (38);
        area.removeFromBottom (6);
        const int third = transport.getWidth() / 3;
        cue.setBounds (transport.removeFromLeft (third).reduced (2, 0));
        play.setBounds (transport.removeFromLeft (third).reduced (2, 0));
        sync.setBounds (transport.reduced (2, 0));

        auto pitch = outer (area, 52);
        range.setBounds (pitch.removeFromTop (20).reduced (1, 0));
        reset.setBounds (pitch.removeFromBottom (20).reduced (1, 0));
        tempo.setBounds (pitch.reduced (0, 4));
        outer (area, 6);

        auto pad = inner (area, juce::jlimit (150, 200, area.getWidth() / 2));
        inner (area, 6);
        jog.setBounds (area);

        const int row = std::min (30, (pad.getHeight() - 56) / 4), cell = pad.getWidth() / 4;
        for (int line = 0; line < 2; ++line)
        {
            auto cells = pad.removeFromTop (row);
            for (int c = 0; c < 4; ++c)
                pads[(size_t) (line * 4 + c)].setBounds (cells.removeFromLeft (cell).reduced (1));
        }
        auto first = pad.removeFromTop (row), second = pad.removeFromTop (row);
        loopIn.setBounds (first.removeFromLeft (cell).reduced (1));
        loopOut.setBounds (first.removeFromLeft (cell).reduced (1));
        loop.setBounds (first.reduced (1));
        for (auto* b : { &half, &twice, &back, &forward })
            b->setBounds (second.removeFromLeft (cell).reduced (1));
        pad.removeFromTop (4);
        auto fx = pad.removeFromTop (std::min (52, pad.getHeight()));
        fxParameter.setBounds (fx.removeFromRight (44));
        fxAmount.setBounds (fx.removeFromRight (44));
        fxOn.setBounds (fx.removeFromTop (fx.getHeight() / 2).reduced (1));
        fxChoice.setBounds (fx.reduced (1));
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::strip);
        g.setColour (deckColour (index));
        g.fillRect (getLocalBounds().removeFromTop (3));
        g.setFont (font (17.0f, true));
        g.setColour (isEnding && juce::Time::getMillisecondCounter() % 800 < 400 ? colour::ledRed : colour::silkscreen);
        g.drawFittedText (clock, clockArea.reduced (4, 0), juce::Justification::centred, 1, 0.7f);
        if (hovered)
        {
            g.setColour (deckColour (index));
            g.drawRect (getLocalBounds(), 3);
        }
    }

    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.isString(); }
    void itemDragEnter (const SourceDetails&) override { hovered = true; repaint(); }
    void itemDragExit (const SourceDetails&) override { hovered = false; repaint(); }
    void itemDropped (const SourceDetails& d) override { itemDragExit (d); view.load (index, juce::File (d.description.toString())); }

private:
    juce::String letter() const { return index == 0 ? "A" : "B"; }

    void showBpmMenu()
    {
        const auto& deck = dj.deck (index);
        if (! deck.isLoaded())
            return;
        juce::PopupMenu menu;
        menu.addSectionHeader (deck.info.bpm > 0.0 ? utf8 ("Tempo d'origine : ") + juce::String (deck.info.bpm, 2) : utf8 ("Tempo non détecté"));
        menu.addItem (utf8 ("Deux fois plus lent"), deck.info.bpm > 0.0, false, [this] { dj.setBpm (index, dj.deck (index).info.bpm * 0.5); });
        menu.addItem (utf8 ("Deux fois plus rapide"), deck.info.bpm > 0.0, false, [this] { dj.setBpm (index, dj.deck (index).info.bpm * 2.0); });
        menu.addItem (utf8 ("Saisir le tempo..."), [this] { askBpm(); });
        menu.addItem ("Battre le tempo au doigt...", [this] { tapBpm(); });
        menu.addSeparator();
        menu.addItem (utf8 ("Un temps tombe ici, à la tête de lecture"), [this] { dj.setFirstBeatHere (index); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (bpm));
    }
    void askBpm()
    {
        box = std::make_unique<juce::AlertWindow> ("Tempo d'origine", "En battements par minute :", juce::MessageBoxIconType::NoIcon, this);
        box->addTextEditor ("bpm", dj.deck (index).info.bpm > 0.0 ? juce::String (dj.deck (index).info.bpm, 2) : juce::String());
        box->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Annuler", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        box->enterModalState (true, juce::ModalCallbackFunction::create ([safe = SafePointer (this)] (int result)
        {
            if (safe == nullptr)
                return;
            if (result == 1)
                safe->dj.setBpm (safe->index, safe->box->getTextEditorContents ("bpm").replaceCharacter (',', '.').getDoubleValue());
            safe->box.reset();
        }));
    }
    void tapBpm()
    {
        struct Tap final : juce::Component
        {
            Tap (DjController& d, int i) : dj (d), index (i)
            {
                button.setButtonText (utf8 ("Cliquez ici à chaque temps"));
                button.setTriggeredOnMouseDown (true);
                button.onClick = [this]
                {
                    dj.tapTempo (index, juce::Time::getMillisecondCounterHiRes() * 0.001);
                    button.setButtonText (++count < 4 ? "Encore..." : juce::String (dj.deck (index).info.bpm, 1) + " BPM");
                };
                addAndMakeVisible (button);
                setSize (220, 60);
            }
            void resized() override { button.setBounds (getLocalBounds()); }
            DjController& dj;
            const int index;
            int count = 0;
            juce::TextButton button;
        };
        juce::CallOutBox::launchAsynchronously (std::make_unique<Tap> (dj, index), bpm.getScreenBounds(), nullptr);
    }

    DjView& view;
    DjController& dj;
    const int index;
    juce::Label title;
    juce::TextButton bpm, output, range, reset, fxChoice, loopIn, loopOut, loop, half, twice, back, forward;
    IconButton eject { IconButton::Icon::eject, "Retirer le morceau" };
    Overview overview;
    Jog jog;
    TempoFader tempo;
    LedButton cue, play, sync, fxOn;
    std::array<juce::TextButton, kNumHotCues> pads;
    LabelledKnob fxAmount, fxParameter;
    std::unique_ptr<juce::AlertWindow> box;
    juce::Rectangle<int> clockArea;
    juce::String clock;
    std::string lastError;
    bool cueHeld = false, hovered = false, isEnding = false;
};

// --- Table de mixage ------------------------------------------------------------------------
class DjView::Table final : public juce::Component
{
public:
    explicit Table (DjView& v) : view (v), dj (v.dj), crossfader ("Crossfader", crossRange()),
                                 record ("REC", utf8 ("Enregistrer le set : tout ce qui sort de L MIX R, en WAV"), colour::ledRed)
    {
        for (int d = 0; d < kNumDecks; ++d)
        {
            const juce::String who = d == 0 ? "Platine A " : "Platine B ";
            auto& s = sides[(size_t) d];
            const auto knob = [&] (std::unique_ptr<LabelledKnob>& k, const juce::String& label, ValueControl::Range r, juce::Colour c, float DjDeck::* field)
            {
                k = std::make_unique<LabelledKnob> (label, who + label, std::move (r), c);
                k->knob.onEdit = [this, d, field] (float value) { dj.edit (d, [&] (DjDeck& deck) { deck.*field = value; }); };
                addAndMakeVisible (*k);
            };
            knob (s.trim, "GAIN", ValueControl::linear (-12.0f, 12.0f, 0.0f, "dB"), colour::knobGain, &DjDeck::trimDb);
            knob (s.high, "AIGU", eqRange(), colour::knobEq, &DjDeck::highDb);
            knob (s.mid, utf8 ("MÉDIUM"), eqRange(), colour::knobEq, &DjDeck::midDb);
            knob (s.low, "GRAVE", eqRange(), colour::knobEq, &DjDeck::lowDb);
            knob (s.filter, "FILTRE", filterRange(), colour::knobAux, &DjDeck::filter);
            s.volume = std::make_unique<Fader> (who + "volume", deckColour (d));
            s.volume->onEdit = [this, d] (float db) { dj.edit (d, [db] (DjDeck& deck) { deck.volumeDb = db; }); };
            s.cue = std::make_unique<LedButton> ("CASQUE", who + utf8 (": écoute au casque, avant le volume et le crossfader"), colour::ledGreen);
            s.cue->onEdit = [this, d] (bool on) { dj.edit (d, [on] (DjDeck& deck) { deck.cue = on; }); };
            for (auto* child : std::initializer_list<juce::Component*> { s.volume.get(), s.cue.get(), &s.meter })
                addAndMakeVisible (child);
        }
        crossfader.setSliderStyle (juce::Slider::LinearHorizontal);
        crossfader.onEdit = [this] (float p) { dj.setCrossfader (p); };
        curve.setTooltip (utf8 ("Courbe du crossfader : fondu progressif, ou coupe franche pour scratcher"));
        curve.onClick = [this] { dj.setSharpCrossfader (! dj.sharpCrossfader()); };
        record.setClickingTogglesState (false);
        record.onClick = [this] { view.toggleRecording(); };
        status.setFont (font (11.5f));
        status.setJustificationType (juce::Justification::centredLeft);
        status.setMinimumHorizontalScale (0.7f);
        delay.setTooltip (utf8 ("Retard entre la console et la sortie principale. Cliquer pour régler les délais et les tampons."));
        delay.onClick = [this] { if (view.onOpenTiming) view.onOpenTiming(); };
        for (auto* child : std::initializer_list<juce::Component*> { &crossfader, &curve, &record, &status, &delay })
            addAndMakeVisible (child);
    }

    void refresh()
    {
        for (int d = 0; d < kNumDecks; ++d)
        {
            const auto& deck = dj.deck (d);
            auto& s = sides[(size_t) d];
            s.trim->knob.setCurrent (deck.trimDb);
            s.high->knob.setCurrent (deck.highDb);
            s.mid->knob.setCurrent (deck.midDb);
            s.low->knob.setCurrent (deck.lowDb);
            s.filter->knob.setCurrent (deck.filter);
            s.volume->setCurrent (deck.volumeDb);
            s.cue->setCurrent (deck.cue);
            s.meter.push (dj.readPeak (d));
        }
        crossfader.setCurrent (dj.crossfader());
        if (const juce::String text = dj.sharpCrossfader() ? "FRANC" : "DOUX"; curve.getButtonText() != text)
            curve.setButtonText (text);
        const double late = view.console.outputDelay().totalMs();
        if (const auto text = utf8 ("RETARD ") + formatMs (late) + utf8 ("  ·  RÉGLER"); delay.getButtonText() != text)
        {
            delay.setButtonText (text);
            delay.setColour (juce::TextButton::textColourOffId, delayColour (late));
        }
        const auto* recorder = dj.recording();
        record.setCurrent (recorder != nullptr);
        if (recorder != nullptr)
            status.setText (recorder->hasFailed() ? utf8 ("Disque plein !") : formatTime (recorder->seconds(), 0), juce::dontSendNotification);
        else if (status.getText() != message)
            status.setText (message, juce::dontSendNotification);
    }
    void setMessage (const juce::String& text) { message = text; status.setTooltip (text); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (6, 6);
        auto top = area.removeFromTop (24);
        record.setBounds (top.removeFromLeft (54).reduced (1));
        top.removeFromLeft (4);
        status.setBounds (top);
        delay.setBounds (area.removeFromTop (20).reduced (1, 0));
        auto bottom = area.removeFromBottom (34);
        curve.setBounds (bottom.removeFromRight (52).reduced (1, 6));
        crossfader.setBounds (bottom);
        area.removeFromBottom (4);
        area.removeFromTop (4);
        const int half = area.getWidth() / 2;
        for (int d = 0; d < kNumDecks; ++d)
        {
            auto& s   = sides[(size_t) d];
            auto part = d == 0 ? area.removeFromLeft (half) : area;
            const auto outer = [d] (juce::Rectangle<int>& r, int w) { return d == 0 ? r.removeFromLeft (w) : r.removeFromRight (w); };
            auto knobs = outer (part, 50);
            const int h = std::min (56, knobs.getHeight() / 5);
            for (auto* k : { s.trim.get(), s.high.get(), s.mid.get(), s.low.get(), s.filter.get() })
                k->setBounds (knobs.removeFromTop (h));
            s.cue->setBounds (part.removeFromBottom (22).reduced (2, 1));
            part.removeFromBottom (2);
            s.volume->setBounds (outer (part, part.getWidth() - 16));
            s.meter.setBounds (part.reduced (2, 6));
        }
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::stripAlt);
        g.setColour (colour::line);
        g.fillRect (getLocalBounds().removeFromTop (3));
        const auto c = crossfader.getBounds();
        g.setFont (font (12.0f, true));
        g.setColour (deckColour (0));
        g.drawText ("A", c.withWidth (12).translated (-2, 0), juce::Justification::centred);
        g.setColour (deckColour (1));
        g.drawText ("B", c.withLeft (c.getRight() - 10), juce::Justification::centred);
    }

private:
    static ValueControl::Range crossRange()
    {
        auto r = ValueControl::linear (-1.0f, 1.0f, 0.0f, {});
        r.fromPosition = [] (float p) { const float v = 2.0f * p - 1.0f; return std::abs (v) < 0.02f ? 0.0f : v; };
        r.text = [] (float v) { return std::abs (v) < 0.01f ? juce::String ("centre") : (v < 0 ? "A " : "B ") + juce::String (juce::roundToInt (std::abs (v) * 100.0f)) + " %"; };
        return r;
    }
    struct Side
    {
        std::unique_ptr<LabelledKnob> trim, high, mid, low, filter;
        std::unique_ptr<Fader> volume;
        std::unique_ptr<LedButton> cue;
        LedMeter meter { 1 };
    };
    DjView& view;
    DjController& dj;
    std::array<Side, kNumDecks> sides;
    ValueControl crossfader;
    juce::TextButton curve, delay;
    LedButton record;
    juce::Label status;
    juce::String message;
};

// --- Ensemble -------------------------------------------------------------------------------
DjView::DjView (ConsoleController& c, DjController& d, const juce::File& r) : console (c), dj (d), recordings (r), browser (d, r)
{
    for (int i = 0; i < kNumDecks; ++i)
    {
        waves[(size_t) i]  = std::make_unique<WaveStrip> (*this, i);
        panels[(size_t) i] = std::make_unique<DeckPanel> (*this, i);
        addAndMakeVisible (*waves[(size_t) i]);
        addAndMakeVisible (*panels[(size_t) i]);
    }
    table = std::make_unique<Table> (*this);
    addAndMakeVisible (*table);
    addAndMakeVisible (browser);
    browser.onLoad = [this] (int deck, const juce::File& file) { load (deck, file); };
}

DjView::~DjView() = default;

void DjView::load (int deck, const juce::File& file)
{
    if (! dj.load (deck, file.getFullPathName().toStdString()))
        table->setMessage (utf8 ("La platine ") + (deck == 0 ? "A" : "B") + utf8 (" joue : arrêtez-la d'abord"));
    else
        table->setMessage ({});
    browser.repaint();
}

void DjView::toggleRecording()
{
    if (dj.recording() != nullptr)
        return stopRecording();
    recordings.createDirectory();
    const auto file = recordings.getNonexistentChildFile ("Set DJ " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S"), ".wav", true);
    if (! dj.startRecording (file.getFullPathName().toStdString(), console.engine().sampleRate()))
        table->setMessage ("Impossible d'enregistrer dans " + recordings.getFullPathName());
}

void DjView::stopRecording()
{
    if (const auto path = dj.stopRecording(); ! path.empty())
        table->setMessage (utf8 ("Enregistré : ") + juce::File (utf8 (path)).getFileName());
}

void DjView::refresh()
{
    for (int d = 0; d < kNumDecks; ++d)
    {
        waves[(size_t) d]->repaint();
        panels[(size_t) d]->refresh();
    }
    table->refresh();
    browser.refresh();
}

bool DjView::handleKey (const juce::KeyPress& key)
{
    const auto cue = [this] (int d)
    {
        const auto& deck = dj.deck (d);
        if (deck.playing || std::abs (dj.position (d) - deck.info.cue) > 0.02) // l'écoute du repère demande de tenir le bouton
        {
            dj.cueDown (d);
            dj.cueUp (d);
        }
    };
    for (int d = 0; d < kNumDecks; ++d)
    {
        const int first = d == 0 ? juce::KeyPress::F1Key : juce::KeyPress::F5Key;
        if (key.isKeyCode (first))          return cue (d), true;
        else if (key.isKeyCode (first + 1)) return dj.togglePlay (d), true;
        else if (key.isKeyCode (first + 2)) return dj.toggleSync (d), true;
    }
    return false;
}

void DjView::resized()
{
    auto area = getLocalBounds();
    const int wave = juce::jlimit (62, 120, getHeight() / 10);
    for (auto& w : waves)
    {
        w->setBounds (area.removeFromTop (wave));
        area.removeFromTop (2);
    }
    auto decks = area.removeFromTop (juce::jlimit (330, 420, area.getHeight() * 6 / 10));
    area.removeFromTop (3);
    browser.setBounds (area);

    const int centre = juce::jlimit (220, 280, decks.getWidth() / 5);
    const int side   = (decks.getWidth() - centre - 6) / 2;
    panels[0]->setBounds (decks.removeFromLeft (side));
    panels[1]->setBounds (decks.removeFromRight (side));
    table->setBounds (decks.reduced (3, 0));
}

void DjView::paint (juce::Graphics& g) { g.fillAll (colour::groove); }
} // namespace c1202::ui
