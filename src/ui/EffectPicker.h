#pragma once

#include "Theme.h"
#include "host/PluginHost.h"

namespace c1202::ui
{
// Recherche et choix d'un effet dans une bulle ancrée à `anchor` : plugins VST d'abord, puis effets
// internes. `onPick` n'est appelé que si l'utilisateur choisit.
void showEffectPicker (PluginHost&, juce::Component& anchor, std::function<void (SlotState)> onPick);
} // namespace c1202::ui
