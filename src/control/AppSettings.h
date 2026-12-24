// Réglages propres à la machine : ils ne voyagent jamais dans une scène.
#pragma once

#include "routing/RouterTypes.h"

#include <string>
#include <string_view>
#include <vector>

namespace c1202
{
struct AppSettings
{
    DeviceAssignments devices;
    std::vector<std::string> pluginFolders; // en plus des dossiers standard de l'OS
    bool consoleView = false;  // console fidèle au lieu du mixeur
    bool rackShown = false;    // panneau « Rack détaillé »
    bool rackDetached = false;

    std::string toJson() const;
    static AppSettings fromJson (std::string_view); // valeurs par défaut si illisible
};
} // namespace c1202
