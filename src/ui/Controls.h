// Commandes élémentaires : potards, faders, boutons à LED, afficheurs.
// Gestes communs : glisser vertical, Maj ou Ctrl = réglage fin, double-clic = valeur d'origine,
// molette, clic droit ou Entrée = saisie au clavier, flèches quand la commande a le focus.
#pragma once

#include "Theme.h"
#include "core/model/ConsoleSpec.h"

#include <functional>

namespace c1202::ui
{
// Base des potards et des faders. La valeur du slider est une POSITION 0..1 ; la conversion vers
// l'unité affichée passe par `fromPosition` et `toPosition`.
class ValueControl : public juce::Slider
{
public:
    struct Range
    {
        std::function<float (float)> fromPosition, toPosition;
        std::function<juce::String (float)> text;
        float defaultValue = 0.0f;
        std::function<float (float)> fromTyped = [] (float v) { return v; }; // « 50 » tapé pour 50 %
    };

    static Range linear (float min, float max, float defaultValue, juce::String unit, int decimals = 1);
    // Départ : de « coupé » (−∞) à +10 dB, 0 dB à midi passé.
    static Range send (float defaultValue = kOffDb);
    static Range fader();
    static Range pan();
    static Range percent(); // 0..1, affiché en %

    ValueControl (const juce::String& parameterName, Range);

    void setCurrent (float value); // depuis l'état : sans notification, ignoré pendant un geste
    void setFromText (const juce::String&); // saisie de l'utilisateur, virgule ou point ; ignorée si illisible
    std::function<void (float)> onEdit;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    juce::String getTextFromValue (double position) override { return range.text (range.fromPosition ((float) position)); }
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

protected:
    void askForValue();
    Range range;
    juce::String parameterName;
};

class Knob final : public ValueControl
{
public:
    Knob (const juce::String& parameterName, Range, juce::Colour cap);
};

// Potard et sa sérigraphie.
class LabelledKnob final : public juce::Component
{
public:
    LabelledKnob (const juce::String& label, const juce::String& parameterName, ValueControl::Range, juce::Colour cap);
    void resized() override;
    void paint (juce::Graphics&) override;
    Knob knob;

private:
    juce::String label;
};

class Fader final : public ValueControl
{
public:
    explicit Fader (const juce::String& parameterName, juce::Colour cap = juce::Colour (0xffd5d8dc));
    void paint (juce::Graphics&) override; // course et graduations en dB
};

// Départ du mixeur : une barre horizontale, son nom à gauche et sa valeur à droite.
class SendBar final : public ValueControl
{
public:
    SendBar (const juce::String& label, const juce::String& parameterName, Range, juce::Colour);
    void paint (juce::Graphics&) override;

private:
    juce::String label;
    juce::Colour tint;
};

// Bouton à enclenchement avec sa couleur d'allumage.
class LedButton final : public juce::TextButton
{
public:
    LedButton (const juce::String& text, const juce::String& description, juce::Colour onColour);
    void setCurrent (bool on) { setToggleState (on, juce::dontSendNotification); }
    std::function<void (bool)> onEdit;
};

// Témoin lumineux seul.
class Led final : public juce::Component, public juce::SettableTooltipClient
{
public:
    Led (const juce::String& label, juce::Colour);
    void setOn (bool);
    void paint (juce::Graphics&) override;

private:
    juce::String label;
    juce::Colour onColour;
    bool lit = false;
};

// Afficheurs, 1 ou 2 colonnes. Montée immédiate, retombée à 20 dB/s, crête tenue une seconde.
class Meter : public juce::Component
{
public:
    explicit Meter (int columns) : columnCount (columns) {}
    void push (float left, float right = 0.0f); // crêtes linéaires, à chaque rafraîchissement

protected:
    // Finesse de l'affichage : l'afficheur n'est redessiné que si ce nombre change.
    virtual int stepsFor (float db) const = 0;
    struct Column { float db = -100.0f, heldDb = -100.0f; juce::uint32 heldSince = 0; };
    std::array<Column, 2> column;
    int columnCount;

private:
    juce::uint32 lastPush = 0;
};

// Chaîne de LED de la console.
class LedMeter final : public Meter
{
public:
    using Meter::Meter;
    void paint (juce::Graphics&) override;

private:
    int stepsFor (float db) const override;
};

// Barre continue du mixeur, à la même échelle que le fader voisin : 0 dB est en face de 0 dB.
class BarMeter final : public Meter
{
public:
    using Meter::Meter;
    void setTravel (float topY, float bottomY); // course du fader, dans les coordonnées de l'afficheur
    void paint (juce::Graphics&) override;

private:
    int stepsFor (float db) const override;
    float yFor (float db) const;
    float top = 0.0f, bottom = 1.0f;
};
} // namespace c1202::ui
