// Réglages propres à la machine : ils ne voyagent jamais dans une scène.
#pragma once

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
    DeviceAssignments devices;
    std::vector<std::string> pluginFolders; // en plus des dossiers standard de l'OS
    MainMode mode = MainMode::mixer;
    std::string studioProject; // dernier projet ouvert ou enregistré ; vide : jamais enregistré
    bool rackShown = false;    // panneau « Rack détaillé »
    bool rackDetached = false;

    std::string toJson() const;
    static AppSettings fromJson (std::string_view); // valeurs par défaut si illisible
};
} // namespace c1202
