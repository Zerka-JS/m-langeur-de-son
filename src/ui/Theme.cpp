#include "Theme.h"

#include <Assets.h>

namespace c1202::ui
{
Theme::Theme()
{
    setColour (juce::ResizableWindow::backgroundColourId, colour::chassis);
    setColour (juce::DocumentWindow::textColourId, colour::silkscreen);
    setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3e434a));
    setColour (juce::TextButton::buttonOnColourId, colour::accent);
    setColour (juce::TextButton::textColourOffId, colour::silkscreen);
    setColour (juce::TextButton::textColourOnId, juce::Colour (0xff101214));
    setColour (juce::ComboBox::backgroundColourId, colour::groove);
    setColour (juce::ComboBox::outlineColourId, colour::line);
    setColour (juce::ComboBox::textColourId, colour::silkscreen);
    setColour (juce::ComboBox::arrowColourId, colour::dim);
    setColour (juce::PopupMenu::backgroundColourId, colour::section);
    setColour (juce::PopupMenu::textColourId, colour::silkscreen);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, colour::accent.withAlpha (0.35f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::Label::textColourId, colour::silkscreen);
    setColour (juce::TextEditor::backgroundColourId, colour::groove);
    setColour (juce::TextEditor::textColourId, colour::silkscreen);
    setColour (juce::TextEditor::outlineColourId, colour::line);
    setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
    setColour (juce::TooltipWindow::backgroundColourId, colour::groove);
    setColour (juce::TooltipWindow::textColourId, colour::silkscreen);
    setColour (juce::ScrollBar::thumbColourId, colour::line);
    setColour (juce::ListBox::backgroundColourId, colour::groove);
}

void Theme::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float position, float start, float end, juce::Slider& slider)
{
    const auto area   = juce::Rectangle<int> (x, y, w, h).toFloat();
    const auto size   = std::min (area.getWidth(), area.getHeight());
    const auto centre = area.getCentre();
    const auto cap    = slider.findColour (juce::Slider::rotarySliderFillColourId);
    const float alpha = slider.isEnabled() ? 1.0f : 0.35f;

    // Graduations sérigraphiées, puis repère de la valeur par défaut.
    g.setColour (colour::dim.withAlpha (0.7f * alpha));
    for (int i = 0; i <= 10; ++i)
    {
        const float angle = start + (end - start) * (float) i / 10.0f;
        const auto outer = centre.getPointOnCircumference (size * 0.49f, angle), inner = centre.getPointOnCircumference (size * (i % 5 == 0 ? 0.41f : 0.44f), angle);
        g.drawLine ({ inner, outer }, i % 5 == 0 ? 1.4f : 0.8f);
    }

    const float r = size * 0.36f;
    const auto body = juce::Rectangle<float> (r * 2, r * 2).withCentre (centre);
    g.setColour (juce::Colours::black.withAlpha (0.45f * alpha));
    g.fillEllipse (body.translated (0, r * 0.12f).expanded (r * 0.06f));
    g.setGradientFill ({ juce::Colour (0xff4b5058).withAlpha (alpha), centre.x, body.getY(), juce::Colour (0xff1c1e21).withAlpha (alpha), centre.x, body.getBottom(), false });
    g.fillEllipse (body);

    const auto top = body.reduced (r * 0.26f);
    g.setGradientFill ({ cap.brighter (0.25f).withMultipliedAlpha (alpha), top.getX(), top.getY(), cap.darker (0.35f).withMultipliedAlpha (alpha), top.getRight(), top.getBottom(), false });
    g.fillEllipse (top);

    const float angle = start + (end - start) * position;
    g.setColour (juce::Colours::white.withAlpha (alpha));
    g.drawLine ({ centre.getPointOnCircumference (r * 0.35f, angle), centre.getPointOnCircumference (r * 0.95f, angle) }, std::max (1.6f, size * 0.05f));

    if (slider.hasKeyboardFocus (false))
    {
        g.setColour (colour::accent);
        g.drawEllipse (body.expanded (1.5f), 1.2f);
    }
}

// Le capuchon du fader reste entier aux deux bouts de sa course.
int Theme::getSliderThumbRadius (juce::Slider& slider)
{
    return slider.getSliderStyle() == juce::Slider::LinearVertical ? std::min (23, slider.getHeight() / 4) : LookAndFeel_V4::getSliderThumbRadius (slider);
}

void Theme::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float position, float, float, juce::Slider::SliderStyle style, juce::Slider& slider)
{
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat();
    if (style != juce::Slider::LinearVertical) // réglages dry/wet et PARAMETER du rack
    {
        const auto track = area.withSizeKeepingCentre (area.getWidth(), 4.0f);
        g.setColour (colour::groove);
        g.fillRoundedRectangle (track, 2.0f);
        g.setColour (slider.findColour (juce::Slider::trackColourId).withMultipliedAlpha (slider.isEnabled() ? 1.0f : 0.4f));
        g.fillRoundedRectangle (track.withRight (position), 2.0f);
        g.setColour (colour::silkscreen);
        g.fillEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre ({ position, area.getCentreY() }));
        return;
    }

    const auto slot = area.withSizeKeepingCentre (5.0f, area.getHeight() + 28.0f);
    g.setColour (juce::Colours::black);
    g.fillRoundedRectangle (slot, 2.5f);
    g.setColour (colour::line);
    g.drawRoundedRectangle (slot, 2.5f, 0.8f);

    const auto cap = juce::Rectangle<float> (std::min (26.0f, area.getWidth()), 40.0f).withCentre ({ area.getCentreX(), position });
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRoundedRectangle (cap.translated (0, 3.0f), 3.0f);
    const auto tint = slider.findColour (juce::Slider::thumbColourId);
    juce::ColourGradient shade (tint.brighter (0.15f), cap.getX(), cap.getY(), tint.darker (0.55f), cap.getX(), cap.getBottom(), false);
    shade.addColour (0.42, tint.darker (0.25f));
    shade.addColour (0.5, tint.darker (0.75f));
    shade.addColour (0.58, tint.brighter (0.05f));
    g.setGradientFill (shade);
    g.fillRoundedRectangle (cap, 3.0f);
    g.setColour (juce::Colours::white);
    g.fillRect (cap.withSizeKeepingCentre (cap.getWidth(), 2.0f));
    if (slider.hasKeyboardFocus (false))
    {
        g.setColour (colour::accent);
        g.drawRoundedRectangle (cap.expanded (1.0f), 3.0f, 1.2f);
    }
}

void Theme::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& base, bool over, bool down)
{
    const auto area = button.getLocalBounds().toFloat().reduced (0.8f);
    auto fill = base.withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.4f);
    if (down) fill = fill.darker (0.2f);
    else if (over) fill = fill.brighter (0.08f);
    g.setGradientFill ({ fill.brighter (0.08f), 0, area.getY(), fill.darker (0.12f), 0, area.getBottom(), false });
    g.fillRoundedRectangle (area, 3.0f);
    g.setColour (button.hasKeyboardFocus (false) ? colour::accent : colour::groove);
    g.drawRoundedRectangle (area, 3.0f, 1.0f);
}

void Theme::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    // Sans les marges de JUCE, trop larges pour les petits boutons d'une tranche.
    g.setFont (getTextButtonFont (button, button.getHeight()));
    g.setColour (button.findColour (button.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId).withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.4f));
    g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (3, 1), juce::Justification::centred, 1, 0.8f);
}

// --- Marque ----------------------------------------------------------------------------------
Brand::Brand() : logo (juce::Drawable::createFromImageData (assets::logo_svg, assets::logo_svgSize)) {}

void Brand::draw (juce::Graphics& g, juce::Rectangle<int> area) const
{
    const auto text = area.removeFromBottom (area.getHeight() / 4).toFloat();
    logo->drawWithin (g, area.toFloat(), juce::RectanglePlacement::centred, 1.0f);

    juce::AttributedString name;
    const auto bold = font (std::min (17.0f, text.getHeight() * 0.85f), true);
    name.append ("MIXEUR ", bold, colour::silkscreen);
    name.append ("2027", bold, colour::accent);
    name.setJustification (juce::Justification::centred);
    name.setWordWrap (juce::AttributedString::none);
    name.draw (g, text);
}
} // namespace c1202::ui
