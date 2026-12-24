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
             defaultValue };
}

ValueControl::Range ValueControl::send (float defaultValue)
{
    // Même loi que les faders, ramenée à −∞..+10 dB.
    const float top = faderDbToPosition (10.0f);
    return { [top] (float p) { return p <= 0.0f ? kOffDb : faderPositionToDb (p * top); },
             [top] (float v) { return v <= kFaderMinDb ? 0.0f : faderDbToPosition (v) / top; },
             [] (float v) { return formatDb (v) + " dB"; },
             defaultValue };
}

ValueControl::Range ValueControl::fader()
{
    return { faderPositionToDb, faderDbToPosition, [] (float v) { return formatDb (v, kFaderMinDb) + " dB"; }, 0.0f };
}

ValueControl::Range ValueControl::pan()
{
    auto r = linear (-1.0f, 1.0f, 0.0f, {});
    r.text = [] (float v)
    {
        const int amount = juce::roundToInt (std::abs (v) * 100.0f);
        return amount == 0 ? juce::String ("Centre") : (v < 0 ? "L" : "R") + juce::String (amount);
    };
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
                const auto text = editor.getText().replaceCharacter (',', '.').trim();
                if (target != nullptr && text.containsAnyOf ("0123456789"))
                    target->setValue (target->range.toPosition (text.getFloatValue()), juce::sendNotificationSync);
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
    g.drawText (label, getLocalBounds().removeFromTop (12), juce::Justification::centred);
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
    g.setFont (font (9.0f));
    for (const float db : { 12.0f, 6.0f, 0.0f, -5.0f, -10.0f, -20.0f, -30.0f, -40.0f, -60.0f })
    {
        const float y = bottom + (top - bottom) * faderDbToPosition (db);
        const bool unity = db == 0.0f;
        g.setColour (unity ? colour::silkscreen : colour::dim.withAlpha (0.75f));
        g.fillRect (centre - 11.0f, y - 0.5f, 22.0f, unity ? 1.6f : 1.0f);
        const auto text = db <= kFaderMinDb ? utf8 ("∞") : juce::String (std::abs ((int) db));
        g.drawText (text, juce::Rectangle<float> (centre - 32.0f, y - 6.0f, 18.0f, 12.0f), juce::Justification::centredRight);
    }
    Slider::paint (g);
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

int LedMeter::litLeds (float db)
{
    int count = 0;
    while (count < spec::kNumMeterLeds && db >= spec::kMeterThresholdsDb[(size_t) count])
        ++count;
    return count;
}

void LedMeter::push (float left, float right)
{
    const auto now = juce::Time::getMillisecondCounter();
    const float fall = 20.0f * (float) std::min<juce::uint32> (now - lastPush, 500) / 1000.0f;
    lastPush = now;
    const std::array<float, 2> input { left, right };
    bool changed = false;
    for (size_t i = 0; i < (size_t) columnCount; ++i)
    {
        auto& c = column[i];
        const int before = litLeds (c.db) * 100 + litLeds (c.heldDb);
        const float db = input[i] > 1e-5f ? 20.0f * std::log10 (input[i]) : -100.0f;
        c.db = std::max (db, c.db - fall);
        if (c.db >= c.heldDb)
        {
            c.heldDb    = c.db;
            c.heldSince = now;
        }
        else if (now - c.heldSince > 1000)
            c.heldDb = c.db;
        changed = changed || before != litLeds (c.db) * 100 + litLeds (c.heldDb);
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
        const int lit = litLeds (column[(size_t) c].db), held = litLeds (column[(size_t) c].heldDb) - 1;
        for (int i = 0; i < spec::kNumMeterLeds; ++i)
        {
            const auto tint = i >= spec::kFirstRedLed ? colour::ledRed : i >= spec::kFirstYellowLed ? colour::ledYellow : colour::ledGreen;
            g.setColour (i < lit || i == held ? tint : tint.withMultipliedBrightness (0.22f));
            g.fillRect (juce::Rectangle<float> (inner.getX() + (float) c * w, inner.getBottom() - (float) (i + 1) * h, w, h).reduced (1.0f, 0.9f));
        }
    }
}
} // namespace c1202::ui
