// Éléments communs au studio et aux platines : formes d'onde, icônes de transport, temps, voies.
#pragma once

#include "Controls.h"
#include "control/ConsoleController.h"
#include "control/MediaPool.h"

namespace c1202::ui
{
juce::Colour channelTint (int channel); // la même que dans le mixeur
juce::Colour deckColour (int deck);
juce::Colour trackColour (int index);

juce::String formatTime (double seconds, int decimals = 1); // 3:07.4
juce::String formatBpm (double bpm);                        // « --- » si inconnu

// Où un lecteur entre dans la console.
// Entrée que le moteur n'a pas, comme VAIO 3 sous Voicemeeter Banana : les platines et le studio peuvent
// quand même jouer dans sa voie.
bool isInternalStrip (const ConsoleController&, int strip);
juce::String internalStripNote (const ConsoleController&);
juce::String destinationName (int destination);
juce::String customName (const ConsoleController&, int channel); // « nom » donné par l'utilisateur, précédé d'une espace ; vide sinon
juce::PopupMenu destinationMenu (const ConsoleController&, int current, std::function<void (int)> choose);

// Une colonne par groupe de tranches, toujours les mêmes groupes : la forme d'onde défile sans scintiller.
struct WaveView
{
    double from = 0.0, perPixel = 0.01; // secondes : bord gauche, et durée d'un pixel
};
// Ne dessine que la partie à rafraîchir. `tint` transparent : couleurs d'après le contenu (grave, médium, aigu).
void drawWaveform (juce::Graphics&, juce::Rectangle<float>, const Media&, WaveView, float gain, juce::Colour tint);

class IconButton final : public juce::Button
{
public:
    enum class Icon { play, stop, record, toStart, loop, metronome, undo, redo, zoomIn, zoomOut, folder, eject, snap, scissors, chevronUp, chevronDown };

    IconButton (Icon, const juce::String& description, juce::Colour onColour = colour::accent);
    void setIcon (Icon i) { if (i != icon) { icon = i; repaint(); } }
    void setCurrent (bool on) { setToggleState (on, juce::dontSendNotification); }
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    Icon icon;
    juce::Colour tint;
};
} // namespace c1202::ui
