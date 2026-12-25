#include "AppSettings.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <type_traits>
#include <utility>

namespace c1202
{
using Json = nlohmann::json;

namespace
{
constexpr std::array<const char*, 4> kModes { "mixer", "console", "studio", "dj" };
constexpr std::array<const char*, EqBand::kNumTypes> kBandTypes { "peak", "lowShelf", "highShelf", "lowPass", "highPass", "notch" };

// Rend la valeur de `key` si elle a le bon type, sinon `fallback`.
template <typename T> T get (const Json& object, const char* key, T fallback)
{
    const auto it = object.find (key);
    if (it == object.end() || ! (std::is_same_v<T, bool> ? it->is_boolean() : std::is_same_v<T, std::string> ? it->is_string() : it->is_number()))
        return fallback;
    return it->template get<T>();
}

Json writeEq (const AppSettings::OutputEq& output)
{
    auto bands = Json::array();
    for (size_t i = 0; i < (size_t) output.eq.numBands; ++i)
    {
        const auto& b = output.eq.bands[i];
        bands.push_back ({ { "type", kBandTypes[(size_t) b.type] }, { "hz", b.hz }, { "gainDb", b.gainDb }, { "q", b.q } });
    }
    return { { "name", output.name }, { "on", output.eq.on }, { "preampDb", output.eq.preampDb }, { "bands", std::move (bands) } };
}

AppSettings::OutputEq readEq (const Json& in)
{
    AppSettings::OutputEq out;
    if (! in.is_object())
        return out;
    out.name        = get<std::string> (in, "name", {});
    out.eq.on       = get (in, "on", false);
    out.eq.preampDb = get (in, "preampDb", 0.0f);
    if (const auto bands = in.find ("bands"); bands != in.end() && bands->is_array())
        for (const auto& b : *bands)
        {
            if (! b.is_object())
                continue;
            const auto type = std::find (kBandTypes.begin(), kBandTypes.end(), get<std::string> (b, "type", {}));
            if (type != kBandTypes.end())
                out.eq.addBand ({ (EqBand::Type) (type - kBandTypes.begin()), get (b, "hz", 1000.0f), get (b, "gainDb", 0.0f), get (b, "q", 0.707f) });
        }
    out.eq.sanitise();
    return out;
}
} // namespace

std::string AppSettings::toJson() const
{
    auto eqs = Json::object();
    for (size_t b = 0; b < outputEq.size(); ++b)
        eqs[kBusNames[b]] = writeEq (outputEq[b]);
    return Json { { "devices", { { "inputs", devices.inputs }, { "outputs", devices.outputs } } },
                  { "outputEq", std::move (eqs) },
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
    if (const auto eqs = root.find ("outputEq"); eqs != root.end() && eqs->is_object())
        for (size_t b = 0; b < s.outputEq.size(); ++b)
            if (const auto it = eqs->find (kBusNames[b]); it != eqs->end())
                s.outputEq[b] = readEq (*it);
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
