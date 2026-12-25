// Couleurs, polices et tracés communs. Les teintes sont approchées d'après les photos du
// constructeur : elles sont toutes ici, pour être recalées d'un seul endroit.
#pragma once

#include "core/util/Decibels.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace c1202::ui
{
namespace colour
{
inline const juce::Colour chassis      { 0xff2b2e33 };
inline const juce::Colour strip        { 0xff33373d };
inline const juce::Colour stripAlt     { 0xff2f3338 };
inline const juce::Colour section      { 0xff24272b };
inline const juce::Colour groove       { 0xff16181a };
inline const juce::Colour line         { 0xff4a4f57 };
inline const juce::Colour silkscreen   { 0xffe4e6e8 };
inline const juce::Colour dim          { 0xffa3a9b1 };
inline const juce::Colour accent       { 0xff4aa3df };

inline const juce::Colour knobGain     { 0xffc9cdd2 };
inline const juce::Colour knobEq       { 0xff3f8fd0 };
inline const juce::Colour knobAux      { 0xffd8a23a };
inline const juce::Colour knobFx       { 0xffc4503f };
inline const juce::Colour knobPan      { 0xff6d747d };
inline const juce::Colour knobMaster   { 0xffc9cdd2 };

inline const juce::Colour ledGreen     { 0xff49d160 };
inline const juce::Colour ledYellow    { 0xfff2c230 };
inline const juce::Colour ledRed       { 0xffff4a3d };
inline const juce::Colour ledBlue      { 0xff55b4ff };
} // namespace colour

inline juce::String utf8 (const char* text) { return juce::String::fromUTF8 (text); }
inline juce::String utf8 (const std::string& text) { return juce::String::fromUTF8 (text.c_str()); }

inline juce::Font font (float height, bool bold = false)
{
    return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
}

inline juce::String formatDb (float db, float offBelow = kOffDb)
{
    if (db <= offBelow)
        return utf8 ("−∞");
    const auto rounded = std::round (db * 10.0f) / 10.0f;
    return (rounded > 0.0f ? "+" : "") + juce::String (rounded + 0.0f, 1);
}

// Logo et nom de l'application. Une seule image, partagée par les vues (juce::SharedResourcePointer).
class Brand final
{
public:
    Brand();
    void draw (juce::Graphics&, juce::Rectangle<int>) const;

private:
    std::unique_ptr<juce::Drawable> logo;
};

class Theme final : public juce::LookAndFeel_V4
{
public:
    Theme();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float position, float start, float end, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float position, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int height) override { return font (std::min (13.0f, (float) height * 0.62f), true); }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return font (13.0f); }
    juce::Font getPopupMenuFont() override { return font (14.0f); }
};
} // namespace c1202::ui
