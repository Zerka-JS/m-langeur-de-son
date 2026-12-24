#include "AppSettings.h"

#include <nlohmann/json.hpp>

namespace c1202
{
using Json = nlohmann::json;

namespace
{
constexpr std::array<const char*, 4> kModes { "mixer", "console", "studio", "dj" };
}

std::string AppSettings::toJson() const
{
    return Json { { "devices", { { "inputs", devices.inputs }, { "outputs", devices.outputs } } },
                  { "pluginFolders", pluginFolders },
                  { "view", kModes[(size_t) mode] },
                  { "studioProject", studioProject },
                  { "rackShown", rackShown },
                  { "rackDetached", rackDetached } }
        .dump (2, ' ', false, Json::error_handler_t::replace);
}

AppSettings AppSettings::fromJson (std::string_view text)
{
    AppSettings s;
    const auto root = Json::parse (text, nullptr, false);
    if (! root.is_object())
        return s;

    const auto readStrings = [] (const Json& parent, const char* key, auto&& store)
    {
        if (const auto it = parent.find (key); it != parent.end() && it->is_array())
            for (size_t i = 0; i < it->size(); ++i)
                if ((*it)[i].is_string())
                    store (i, (*it)[i].get<std::string>());
    };
    const auto readBool = [&root] (const char* key, bool& out)
    {
        if (const auto it = root.find (key); it != root.end() && it->is_boolean())
            out = it->get<bool>();
    };

    if (const auto d = root.find ("devices"); d != root.end() && d->is_object())
    {
        readStrings (*d, "inputs", [&s] (size_t i, std::string v) { if (i < s.devices.inputs.size()) s.devices.inputs[i] = std::move (v); });
        readStrings (*d, "outputs", [&s] (size_t i, std::string v) { if (i < s.devices.outputs.size()) s.devices.outputs[i] = std::move (v); });
    }
    readStrings (root, "pluginFolders", [&s] (size_t, std::string v) { s.pluginFolders.push_back (std::move (v)); });
    if (bool consoleView = false; readBool ("consoleView", consoleView), consoleView) // réglages d'avant le studio
        s.mode = MainMode::console;
    if (const auto it = root.find ("view"); it != root.end() && it->is_string())
        for (size_t i = 0; i < kModes.size(); ++i)
            if (it->get<std::string>() == kModes[i])
                s.mode = (MainMode) i;
    if (const auto it = root.find ("studioProject"); it != root.end() && it->is_string())
        s.studioProject = it->get<std::string>();
    readBool ("rackShown", s.rackShown);
    readBool ("rackDetached", s.rackDetached);
    return s;
}
} // namespace c1202
