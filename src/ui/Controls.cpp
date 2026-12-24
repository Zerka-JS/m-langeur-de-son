#include "Controls.h"

#include "core/util/FaderTaper.h"

namespace c1202::ui
{
// --- Plages ---------------------------------------------------------------------------------
ValueControl::Range ValueControl::linear (float min, float max, float defaultValue, juce::String unit, int decimals)
{
    return { [=] (float p) { return min + (max - min) * p; },
             [=] (float v) { return (v - min) / (max - min); },
             [=] (float v)
             {
                 if (unit == "dB")
                     return formatDb (v, -1000.0f) + " dB";
                 return juce::String (v, decimals) + (unit.isEmpty() ? juce::String() : " " + unit);
             },
             defaultValue, [] (float v) { return v; } };
}

ValueControl::Range ValueControl::send (float defaultValue)
{
    // Même loi que les faders, ramenée à −∞..+10 dB.
    const float top = faderDbToPosition (10.0f);
    return { [top] (float p) { return p <= 0.0f ? kOffDb : faderPositionToDb (p * top); },
             [top] (float v) { return v <= kFaderMinDb ? 0.0f : faderDbToPosition (v) / top; },
             [] (float v) { return formatDb (v) + " dB"; },
             defaultValue, [] (float v) { return v; } };
}

ValueControl::Range ValueControl::fader()
{
    return { faderPositionToDb, faderDbToPosition, [] (float v) { return formatDb (v, kFaderMinDb) + " dB"; }, 0.0f, [] (float v) { return v; } };
}

ValueControl::Range ValueControl::pan()
{
    auto r = linear (-1.0f, 1.0f, 0.0f, {});
    r.text = [] (float v)
    {
        const int amount = juce::roundToInt (std::abs (v) * 100.0f);
        return amount == 0 ? juce::String ("Centre") : (v < 0 ? "L" : "R") + juce::String (amount);
    };
    r.fromTyped = [] (float v) { return v / 100.0f; };
    return r;
}

ValueControl::Range ValueControl::percent()
{
    auto r = linear (0.0f, 1.0f, 0.5f, {});
    r.text = [] (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + " %"; };
    r.fromTyped = [] (float v) { return v / 100.0f; };
    return r;
}

// --- Potards et faders ----------------------------------------------------------------------
ValueControl::ValueControl (const juce::String& name, Range r) : range (std::move (r)), parameterName (name)
{
    setRange (0.0, 1.0);
    setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    setDoubleClickReturnValue (true, range.toPosition (range.defaultValue));
    setVelocityModeParameters (0.6, 0, 0.05, true, juce::ModifierKeys::shiftModifier);
    setPopupDisplayEnabled (true, true, nullptr);
    setPopupMenuEnabled (false);
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);
    setTitle (name);
    setCurrent (range.defaultValue);
    onValueChange = [this]
    {
        if (onEdit)
            onEdit (std::round (range.fromPosition ((float) getValue()) * 100.0f) / 100.0f); // au centième : lisible dans les scènes
    };
}

void ValueControl::setCurrent (float value)
{
    if (! isMouseButtonDown())
        setValue (range.toPosition (value), juce::dontSendNotification);
}

void ValueControl::setFromText (const juce::String& typed)
{
    const auto text = typed.replaceCharacter (',', '.').replaceCharacter ((juce::juce_wchar) 0x2212, '-').trim();
    if (text.containsAnyOf ("0123456789"))
        setValue (range.toPosition (range.fromTyped (text.getFloatValue())), juce::sendNotificationSync);
}

void ValueControl::mouseEnter (const juce::MouseEvent& e)
{
    setTooltip (parameterName + " : " + getTextFromValue (getValue()));
    Slider::mouseEnter (e);
}

void ValueControl::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        askForValue();
    else
        Slider::mouseDown (e);
}

bool ValueControl::keyPressed (const juce::KeyPress& key)
{
    const double step = key.getModifiers().isShiftDown() ? 0.002 : 0.01;
    if (key.isKeyCode (juce::KeyPress::upKey) || key.isKeyCode (juce::KeyPress::rightKey))
        setValue (getValue() + step, juce::sendNotificationSync);
    else if (key.isKeyCode (juce::KeyPress::downKey) || key.isKeyCode (juce::KeyPress::leftKey))
        setValue (getValue() - step, juce::sendNotificationSync);
    else if (key.isKeyCode (juce::KeyPress::returnKey))
        askForValue();
    else if (key.isKeyCode (juce::KeyPress::deleteKey) || key.isKeyCode (juce::KeyPress::backspaceKey))
        setValue (range.toPosition (range.defaultValue), juce::sendNotificationSync);
    else
        return false;
    return true;
}

void ValueControl::askForValue()
{
    // Petite bulle de saisie. Entrée valide, Échap ou un clic ailleurs annule.
    struct Entry final : juce::Component
    {
        Entry (juce::Component::SafePointer<ValueControl> target, const juce::String& name, const juce::String& current)
        {
            title.setText (name, juce::dontSendNotification);
            title.setFont (font (12.0f));
            title.setJustificationType (juce::Justification::centred);
            editor.setText (current.retainCharacters ("0123456789.,-+"));
            editor.setJustification (juce::Justification::centred);
            editor.setSelectAllWhenFocused (true);
            editor.onEscapeKey = [this] { dismiss(); };
            editor.onReturnKey = [this, target]
            {
                if (target != nullptr)
                    target->setFromText (editor.getText());
                dismiss();
            };
            addAndMakeVisible (title);
            addAndMakeVisible (editor);
            setSize (130, 48);
        }
        void resized() override { title.setBounds (0, 0, getWidth(), 18); editor.setBounds (4, 20, getWidth() - 8, 24); }
        void parentHierarchyChanged() override { if (isShowing()) editor.grabKeyboardFocus(); }
        void dismiss() { if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss(); }
        juce::Label title;
        juce::TextEditor editor;
    };
    juce::CallOutBox::launchAsynchronously (std::make_unique<Entry> (this, parameterName, getTextFromValue (getValue())), getScreenBounds(), nullptr);
}

Knob::Knob (const juce::String& name, Range r, juce::Colour cap) : ValueControl (name, std::move (r))
{
    setSliderStyle (juce::Slider::RotaryVerticalDrag);
    setRotaryParameters (juce::MathConstants<float>::pi * 1.2f, juce::MathConstants<float>::pi * 2.8f, true);
    setMouseDragSensitivity (220);
    setColour (juce::Slider::rotarySliderFillColourId, cap);
}

LabelledKnob::LabelledKnob (const juce::String& text, const juce::String& parameterName, ValueControl::Range r, juce::Colour cap)
    : knob (parameterName, std::move (r), cap), label (text)
{
    addAndMakeVisible (knob);
}

void LabelledKnob::resized() { knob.setBounds (getLocalBounds().withTrimmedTop (12)); }

void LabelledKnob::paint (juce::Graphics& g)
{
    g.setColour (colour::silkscreen.withAlpha (isEnabled() ? 1.0f : 0.4f));
    g.setFont (font (10.5f, true));
    g.drawFittedText (label, getLocalBounds().removeFromTop (12), juce::Justification::centred, 1, 0.75f);
}

Fader::Fader (const juce::String& name, juce::Colour cap) : ValueControl (name, fader())
{
    setSliderStyle (juce::Slider::LinearVertical);
    setSliderSnapsToMousePosition (false); // attraper le capuchon ne le fait jamais sauter
    setColour (juce::Slider::thumbColourId, cap);
}

void Fader::paint (juce::Graphics& g)
{
    const float top = getPositionOfValue (1.0), bottom = getPositionOfValue (0.0), centre = (float) getWidth() * 0.5f;
    const bool numbers = centre >= 26.0f; // dans une colonne étroite, seulement les traits
    g.setFont (font (9.0f));
    for (const float db : { 12.0f, 6.0f, 0.0f, -5.0f, -10.0f, -20.0f, -30.0f, -40.0f, -60.0f })
    {
        const float y = bottom + (top - bottom) * faderDbToPosition (db);
        const bool unity = db == 0.0f;
        g.setColour (unity ? colour::silkscreen : colour::dim.withAlpha (0.75f));
        g.fillRect (centre - 11.0f, y - 0.5f, 22.0f, unity ? 1.6f : 1.0f);
        if (! numbers)
            continue;
        const auto text = db <= kFaderMinDb ? utf8 ("∞") : juce::String (std::abs ((int) db));
        g.drawText (text, juce::Rectangle<float> (centre - 32.0f, y - 6.0f, 18.0f, 12.0f), juce::Justification::centredRight);
    }
    Slider::paint (g);
}

SendBar::SendBar (const juce::String& text, const juce::String& name, Range r, juce::Colour c)
    : ValueControl (name, std::move (r)), label (text), tint (c)
{
    setSliderStyle (juce::Slider::LinearHorizontal);
    setSliderSnapsToMousePosition (false);
}

void SendBar::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat().reduced (0.5f);
    const float position = (float) getValue();
    g.setColour (colour::groove);
    g.fillRoundedRectangle (area, 3.0f);
    if (position > 0.0f)
    {
        g.setColour (tint.withMultipliedBrightness (0.72f));
        g.fillRoundedRectangle (area.withWidth (std::max (4.0f, area.getWidth() * position)), 3.0f);
    }
    g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
    g.drawRoundedRectangle (area, 3.0f, 0.8f);

    const auto text = getLocalBounds().reduced (5, 0);
    g.setColour (position > 0.0f ? colour::silkscreen : colour::dim);
    g.setFont (font (10.5f, true));
    g.drawText (label, text, juce::Justification::centredLeft);
    g.setFont (font (10.5f));
    auto figure = getTextFromValue (getValue()).upToFirstOccurrenceOf (" ", false, false);
    if (figure.length() > 4) // « -12.0 » : la décimale ne tient pas dans une colonne étroite
        figure = juce::String (juce::roundToInt (figure.getFloatValue()));
    g.drawText (figure, text, juce::Justification::centredRight);
}

// --- Boutons et témoins ---------------------------------------------------------------------
LedButton::LedButton (const juce::String& caption, const juce::String& description, juce::Colour on) : juce::TextButton (caption)
{
    setTooltip (description);
    setTitle (description);
    setClickingTogglesState (true);
    setColour (juce::TextButton::buttonOnColourId, on);
    onClick = [this]
    {
        if (onEdit)
            onEdit (getToggleState());
    };
}

Led::Led (const juce::String& text, juce::Colour c) : label (text), onColour (c) {}

void Led::setOn (bool on)
{
    if (std::exchange (lit, on) != on)
        repaint();
}

void Led::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    const auto dot = area.removeFromLeft (area.getHeight()).withSizeKeepingCentre (8.0f, 8.0f);
    if (lit)
    {
        g.setColour (onColour.withAlpha (0.3f));
        g.fillEllipse (dot.expanded (3.0f));
    }
    g.setColour (lit ? onColour : onColour.darker (2.2f));
    g.fillEllipse (dot);
    g.setColour (colour::silkscreen);
    g.setFont (font (9.5f, true));
    g.drawText (label, area, juce::Justification::centredLeft);
}

int LedMeter::stepsFor (float db) const
{
    int count = 0;
    while (count < spec::kNumMeterLeds && db >= spec::kMeterThresholdsDb[(size_t) count])
        ++count;
    return count;
}

void Meter::push (float left, float right)
{
    const auto now = juce::Time::getMillisecondCounter();
    const float fall = 20.0f * (float) std::min<juce::uint32> (now - lastPush, 500) / 1000.0f;
    lastPush = now;
    const std::array<float, 2> input { left, right };
    bool changed = false;
    for (size_t i = 0; i < (size_t) columnCount; ++i)
    {
        auto& c = column[i];
        const int before = stepsFor (c.db) * 1000 + stepsFor (c.heldDb);
        const float db = input[i] > 1e-5f ? 20.0f * std::log10 (input[i]) : -100.0f;
        c.db = std::max (db, c.db - fall);
        if (c.db >= c.heldDb)
        {
            c.heldDb    = c.db;
            c.heldSince = now;
        }
        else if (now - c.heldSince > 1000)
            c.heldDb = c.db;
        changed = changed || before != stepsFor (c.db) * 1000 + stepsFor (c.heldDb);
    }
    if (changed)
        repaint();
}

void LedMeter::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour (colour::groove);
    g.fillRoundedRectangle (area, 2.0f);
    const auto inner = area.reduced (2.0f);
    const float w = inner.getWidth() / (float) columnCount, h = inner.getHeight() / (float) spec::kNumMeterLeds;
    for (int c = 0; c < columnCount; ++c)
    {
        const int lit = stepsFor (column[(size_t) c].db), held = stepsFor (column[(size_t) c].heldDb) - 1;
        for (int i = 0; i < spec::kNumMeterLeds; ++i)
        {
            const auto tint = i >= spec::kFirstRedLed ? colour::ledRed : i >= spec::kFirstYellowLed ? colour::ledYellow : colour::ledGreen;
            g.setColour (i < lit || i == held ? tint : tint.withMultipliedBrightness (0.22f));
            g.fillRect (juce::Rectangle<float> (inner.getX() + (float) c * w, inner.getBottom() - (float) (i + 1) * h, w, h).reduced (1.0f, 0.9f));
        }
    }
}

void BarMeter::setTravel (float topY, float bottomY)
{
    top    = topY;
    bottom = bottomY;
    repaint();
}

float BarMeter::yFor (float db) const { return bottom + (top - bottom) * faderDbToPosition (db); }

int BarMeter::stepsFor (float db) const { return db <= kFaderMinDb ? 0 : 1 + juce::roundToInt (bottom - yFor (db)); }

void BarMeter::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour (juce::Colours::black);
    g.fillRoundedRectangle (area, 2.0f);
    const float w = area.getWidth() / (float) columnCount;
    for (int c = 0; c < columnCount; ++c)
    {
        const auto& data = column[(size_t) c];
        const auto bar = juce::Rectangle<float> ((float) c * w, 0.0f, w, area.getHeight()).reduced (1.0f, 0.0f);
        const auto zone = [&] (float fromDb, float toDb, juce::Colour tint) // éclairée jusqu'au niveau, en veilleuse au-delà
        {
            const float low = yFor (fromDb), high = yFor (toDb), level = juce::jlimit (high, low, yFor (data.db));
            g.setColour (tint.withMultipliedBrightness (0.16f));
            g.fillRect (bar.withTop (high).withBottom (low));
            if (data.db > fromDb)
            {
                g.setColour (tint);
                g.fillRect (bar.withTop (level).withBottom (low));
            }
        };
        zone (kFaderMinDb, -12.0f, colour::ledGreen);
        zone (-12.0f, -3.0f, colour::ledYellow);
        zone (-3.0f, 0.0f, colour::ledRed);
        if (data.heldDb > kFaderMinDb)
        {
            g.setColour (data.heldDb >= -3.0f ? colour::ledRed : colour::silkscreen);
            g.fillRect (bar.withY (yFor (std::min (data.heldDb, 6.0f)) - 1.0f).withHeight (1.6f));
        }
    }
}
} // namespace c1202::ui
