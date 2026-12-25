// Réglages propres à la machine : ils ne voyagent jamais dans une scène.
#pragma once

#include "core/dsp/ParametricEq.h"
#include "routing/RouterTypes.h"

#include <string>
#include <string_view>
#include <vector>

namespace c1202
{
// Ce que montre la fenêtre. Le studio et les platines gardent toujours le mélangeur à leur côté.
enum class MainMode { mixer, console, studio, dj };

struct AppSettings
{
    // Correction du casque branché sur chaque sortie. Nom : « Sennheiser HD 600 (oratory1990) ».
    struct OutputEq { std::string name; EqSettings eq; };

    DeviceAssignments devices;
    std::array<OutputEq, kNumHardwareBuses> outputEq;
    std::vector<std::string> pluginFolders; // en plus des dossiers standard de l'OS
    MainMode mode = MainMode::mixer;
    std::string studioProject; // dernier projet ouvert ou enregistré ; vide : jamais enregistré
    bool rackShown = false;    // panneau « Rack détaillé »
    bool rackDetached = false;

    std::string toJson() const;
    static AppSettings fromJson (std::string_view); // valeurs par défaut si illisible
};
} // namespace c1202
