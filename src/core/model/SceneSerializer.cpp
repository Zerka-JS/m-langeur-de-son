#include "SceneSerializer.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace c1202::scene
{
namespace
{
using Json = nlohmann::ordered_json;

// --- Écriture -------------------------------------------------------------------------------
const char* monoSourceName (MonoSource s)
{
    switch (s)
    {
        case MonoSource::right: return "right";
        case MonoSource::sum:   return "sum";
        case MonoSource::left:  break;
    }
    return "left";
}

Json writeRoutes (const RouteMask& routes)
{
    auto names = Json::array();
    for (int b = 0; b < kNumBuses; ++b)
        if (routes[(size_t) b])
            names.push_back (kBusNames[(size_t) b]);
    return names;
}

Json writeBus (int bus) { return bus == kUnassigned ? Json (nullptr) : Json (kBusNames[(size_t) bus]); }

Json writeRack (const RackState& rack)
{
    auto slots = Json::array();
    for (const auto& s : rack.slots)
    {
        Json slot;
        if (s.kind == SlotState::Kind::plugin)
        {
            slot["type"]   = "plugin";
            slot["plugin"] = { { "format", s.plugin.format }, { "uid", s.plugin.uid }, { "name", s.plugin.name },
                               { "manufacturer", s.plugin.manufacturer }, { "version", s.plugin.version },
                               { "pathHints", { { "windows", s.plugin.windowsPath }, { "linux", s.plugin.linuxPath } } } };
            slot["state"]  = s.pluginState;
        }
        else
        {
            slot["type"]      = "builtin";
            slot["program"]   = s.program + 1; // numérotation 1-16 de la console
            slot["parameter"] = s.parameter;
        }
        slot["bypass"]   = s.bypass;
        slot["wet"]      = s.wet;
        slot["parallel"] = s.parallel;
        slots.push_back (std::move (slot));
    }
    return { { "bypass", rack.bypass }, { "slots", std::move (slots) } };
}

// --- Lecture --------------------------------------------------------------------------------
// Une clé absente ou d'un type inattendu laisse la valeur par défaut en place.
void read (const Json& j, const char* key, float& out)
{
    if (const auto it = j.find (key); it != j.end() && it->is_number())
        out = it->get<float>();
}

void read (const Json& j, const char* key, bool& out)
{
    if (const auto it = j.find (key); it != j.end() && it->is_boolean())
        out = it->get<bool>();
}

void read (const Json& j, const char* key, std::string& out)
{
    if (const auto it = j.find (key); it != j.end() && it->is_string())
        out = it->get<std::string>();
}

int parseBus (const Json& value, int fallback)
{
    if (value.is_null())
        return kUnassigned;
    if (value.is_string())
        for (int b = 0; b < kNumBuses; ++b)
            if (value.get_ref<const std::string&>() == kBusNames[(size_t) b])
                return b;
    return fallback;
}

void readBus (const Json& j, const char* key, int& out)
{
    if (const auto it = j.find (key); it != j.end())
        out = parseBus (*it, out);
}

// Strips numérotés à partir de 1 dans le fichier, null si non affecté.
void readStrip (const Json& j, const char* key, int& out)
{
    if (const auto it = j.find (key); it != j.end())
    {
        if (it->is_null())
            out = kUnassigned;
        else if (it->is_number_integer())
        {
            const auto n = it->get<std::int64_t>();
            out = n >= 1 && n <= kNumStrips ? (int) n - 1 : kUnassigned;
        }
    }
}

Json writeStrip (int strip) { return strip == kUnassigned ? Json (nullptr) : Json (strip + 1); }

void readRoutes (const Json& j, const char* key, RouteMask& out)
{
    if (const auto it = j.find (key); it != j.end() && it->is_array())
    {
        out.fill (false);
        for (const auto& name : *it)
            if (const auto bus = parseBus (name, kUnassigned); bus != kUnassigned)
                out[(size_t) bus] = true;
    }
}

void readRack (const Json& parent, const char* key, RackState& out)
{
    const auto it = parent.find (key);
    if (it == parent.end() || ! it->is_object())
        return;

    out = {};
    read (*it, "bypass", out.bypass);
    const auto slots = it->find ("slots");
    if (slots == it->end() || ! slots->is_array())
        return;

    for (const auto& j : *slots)
    {
        if (! j.is_object())
            continue;

        SlotState s;
        std::string type;
        read (j, "type", type);
        if (type == "plugin")
        {
            s.kind = SlotState::Kind::plugin;
            if (const auto p = j.find ("plugin"); p != j.end() && p->is_object())
            {
                read (*p, "format", s.plugin.format);
                read (*p, "uid", s.plugin.uid);
                read (*p, "name", s.plugin.name);
                read (*p, "manufacturer", s.plugin.manufacturer);
                read (*p, "version", s.plugin.version);
                if (const auto h = p->find ("pathHints"); h != p->end() && h->is_object())
                {
                    read (*h, "windows", s.plugin.windowsPath);
                    read (*h, "linux", s.plugin.linuxPath);
                }
            }
            read (j, "state", s.pluginState);
        }
        else if (type == "builtin")
        {
            if (const auto p = j.find ("program"); p != j.end() && p->is_number_integer())
                s.program = (int) std::clamp<std::int64_t> (p->get<std::int64_t>() - 1, 0, spec::kNumPrograms - 1);
            read (j, "parameter", s.parameter);
        }
        else
            continue; // type inconnu : slot ignoré

        read (j, "bypass", s.bypass);
        read (j, "wet", s.wet);
        read (j, "parallel", s.parallel);
        out.slots.push_back (std::move (s));
    }
}
} // namespace

std::string toJson (const ConsoleState& state)
{
    Json root;
    root["format"]  = kFormatName;
    root["version"] = kFormatVersion;
    root["name"]    = state.sceneName;

    auto channels = Json::array();
    for (const auto& c : state.channels)
    {
        Json j;
        j["name"]          = c.name;
        j["strip"]         = writeStrip (c.strip);
        j["monoSource"]    = monoSourceName (c.monoSource);
        j["usbInput"]      = c.usbInput;
        j["pad"]           = c.pad;
        j["lowCut"]        = c.lowCut;
        j["gainDb"]        = c.gainDb;
        j["eq"]            = { { "highDb", c.eqHighDb }, { "midDb", c.eqMidDb }, { "lowDb", c.eqLowDb } };
        j["auxDb"]         = c.auxDb;
        j["auxPreFader"]   = c.auxPreFader;
        j["fxDb"]          = c.fxDb;
        j["pan"]           = c.pan;
        j["faderDb"]       = c.faderDb;
        j["mute"]          = c.mute;
        j["solo"]          = c.solo;
        j["pfl"]           = c.pfl;
        j["routes"]        = writeRoutes (c.routes);
        j["insertPre"]     = writeRack (c.preFaderInsert);
        j["insertPost"]    = writeRack (c.postFaderInsert);
        channels.push_back (std::move (j));
    }
    root["channels"] = std::move (channels);

    auto fx = Json::array();
    for (const auto& b : state.fx)
        fx.push_back ({ { "on", b.on }, { "sendDb", b.sendDb }, { "returnToMixDb", b.returnToMixDb },
                        { "returnToAuxDb", b.returnToAuxDb }, { "routes", writeRoutes (b.routes) }, { "rack", writeRack (b.rack) } });
    root["fxBuses"] = std::move (fx);

    Json buses;
    for (int b = 0; b < kNumBuses; ++b)
        buses[kBusNames[(size_t) b]] = { { "gainDb", state.buses[(size_t) b].gainDb }, { "mute", state.buses[(size_t) b].mute } };
    root["buses"] = std::move (buses);

    root["usbReturn"] = { { "strip", writeStrip (state.usbReturn.strip) }, { "gainDb", state.usbReturn.gainDb },
                          { "mute", state.usbReturn.mute }, { "routes", writeRoutes (state.usbReturn.routes) },
                          { "insert", writeRack (state.usbReturn.insert) } };

    const auto& m = state.master;
    root["master"] = { { "phantom48V", m.phantom48V }, { "auxSendDb", m.auxSendDb }, { "mainBus", writeBus (m.mainBus) },
                       { "monitorBus", writeBus (m.monitorBus) }, { "auxBus", writeBus (m.auxBus) },
                       { "insert", writeRack (m.insert) } };
    root["rackBypass"]          = state.rackBypass;
    root["latencyCompensation"] = state.latencyCompensation;

    // « replace » : un nom de plugin mal encodé ne doit pas empêcher d'enregistrer la session.
    return root.dump (2, ' ', false, Json::error_handler_t::replace);
}

LoadResult fromJson (std::string_view text)
{
    const auto root = Json::parse (text, nullptr, false);
    if (root.is_discarded())
        return { {}, "Le fichier n'est pas un document JSON valide." };
    if (! root.is_object())
        return { {}, "Le fichier n'est pas une scène Console 1202." };

    std::string format;
    read (root, "format", format);
    if (format != kFormatName)
        return { {}, "Le fichier n'est pas une scène Console 1202." };

    const auto version = root.find ("version");
    if (version == root.end() || ! version->is_number_integer())
        return { {}, "Version de scène absente." };
    if (version->get<std::int64_t>() > kFormatVersion)
        return { {}, "Cette scène vient d'une version plus récente de l'application." };

    auto s = ConsoleState::makeDefault();
    read (root, "name", s.sceneName);

    if (const auto channels = root.find ("channels"); channels != root.end() && channels->is_array())
        for (size_t i = 0; i < std::min (channels->size(), s.channels.size()); ++i)
        {
            const auto& j = (*channels)[i];
            auto& c = s.channels[i];
            if (! j.is_object())
                continue;

            read (j, "name", c.name);
            readStrip (j, "strip", c.strip);
            std::string mono;
            read (j, "monoSource", mono);
            c.monoSource = mono == "right" ? MonoSource::right : mono == "sum" ? MonoSource::sum : MonoSource::left;
            read (j, "usbInput", c.usbInput);
            read (j, "pad", c.pad);
            read (j, "lowCut", c.lowCut);
            read (j, "gainDb", c.gainDb);
            if (const auto eq = j.find ("eq"); eq != j.end() && eq->is_object())
            {
                read (*eq, "highDb", c.eqHighDb);
                read (*eq, "midDb", c.eqMidDb);
                read (*eq, "lowDb", c.eqLowDb);
            }
            read (j, "auxDb", c.auxDb);
            read (j, "auxPreFader", c.auxPreFader);
            if (const auto sends = j.find ("fxDb"); sends != j.end() && sends->is_array())
                for (size_t f = 0; f < std::min (sends->size(), c.fxDb.size()); ++f)
                    if ((*sends)[f].is_number())
                        c.fxDb[f] = (*sends)[f].get<float>();
            read (j, "pan", c.pan);
            read (j, "faderDb", c.faderDb);
            read (j, "mute", c.mute);
            read (j, "solo", c.solo);
            read (j, "pfl", c.pfl);
            readRoutes (j, "routes", c.routes);
            readRack (j, "insertPre", c.preFaderInsert);
            readRack (j, "insertPost", c.postFaderInsert);
        }

    // Premières scènes : destinations communes aux quatre bus d'effets, rangées dans « master ».
    if (const auto m = root.find ("master"); m != root.end() && m->is_object())
        for (auto& bus : s.fx)
            readRoutes (*m, "fxReturnRoutes", bus.routes);

    if (const auto fx = root.find ("fxBuses"); fx != root.end() && fx->is_array())
        for (size_t i = 0; i < std::min (fx->size(), s.fx.size()); ++i)
            if (const auto& j = (*fx)[i]; j.is_object())
            {
                read (j, "on", s.fx[i].on);
                read (j, "sendDb", s.fx[i].sendDb);
                read (j, "returnToMixDb", s.fx[i].returnToMixDb);
                read (j, "returnToAuxDb", s.fx[i].returnToAuxDb);
                readRoutes (j, "routes", s.fx[i].routes);
                readRack (j, "rack", s.fx[i].rack);
            }

    if (const auto buses = root.find ("buses"); buses != root.end() && buses->is_object())
        for (int b = 0; b < kNumBuses; ++b)
            if (const auto j = buses->find (kBusNames[(size_t) b]); j != buses->end() && j->is_object())
            {
                read (*j, "gainDb", s.buses[(size_t) b].gainDb);
                read (*j, "mute", s.buses[(size_t) b].mute);
            }

    if (const auto u = root.find ("usbReturn"); u != root.end() && u->is_object())
    {
        readStrip (*u, "strip", s.usbReturn.strip);
        read (*u, "gainDb", s.usbReturn.gainDb);
        read (*u, "mute", s.usbReturn.mute);
        readRoutes (*u, "routes", s.usbReturn.routes);
        readRack (*u, "insert", s.usbReturn.insert);
    }

    if (const auto m = root.find ("master"); m != root.end() && m->is_object())
    {
        read (*m, "phantom48V", s.master.phantom48V);
        read (*m, "auxSendDb", s.master.auxSendDb);
        readBus (*m, "mainBus", s.master.mainBus);
        readBus (*m, "monitorBus", s.master.monitorBus);
        readBus (*m, "auxBus", s.master.auxBus);
        readRack (*m, "insert", s.master.insert);
    }
    read (root, "rackBypass", s.rackBypass);
    read (root, "latencyCompensation", s.latencyCompensation);

    s.sanitise();
    return { std::move (s), {} };
}
} // namespace c1202::scene
