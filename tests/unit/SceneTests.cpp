#include "control/AppSettings.h"
#include "core/model/SceneSerializer.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

using namespace c1202;

TEST_SUITE_BEGIN ("scene");

namespace
{
ConsoleState busyScene()
{
    auto s = ConsoleState::makeDefault();
    s.sceneName = "Répétition « été »";
    auto& c = s.channels[0];
    c.pad = c.lowCut = c.mute = c.pfl = true;
    c.gainDb = 12.5f;
    c.eqMidDb = -3.25f;
    c.pan = -0.5f;
    c.faderDb = -7.5f;
    c.monoSource = MonoSource::sum;
    c.fxDb = { -6.0f, kOffDb, 3.0f, kOffDb };
    c.routes = { false, true, false, true, false, false, true, false };
    s.channels[7].usbInput = true;
    s.channels[5].strip = kUnassigned;

    SlotState plugin;
    plugin.kind = SlotState::Kind::plugin;
    plugin.plugin = { "VST3", "Réverbe", "Acme", "1.2", "abc123", "C:\\VST3\\R.vst3", "/usr/lib/vst3/R.vst3" };
    plugin.pluginState = "QUJD";
    plugin.wet = 0.4f;
    plugin.parallel = plugin.bypass = true;
    c.postFaderInsert.slots = { SlotState {}, plugin };
    s.fx[2].rack.bypass = true;
    s.buses[B2] = { -12.0f, true };
    s.master.auxBus = kUnassigned;
    s.fx[1].routes = { true, true, false, false, false, false, false, true };
    s.usbReturn.insert.slots = { SlotState {} };
    s.latencyCompensation = false;
    return s;
}
} // namespace

TEST_CASE ("une scène complète survit à un aller-retour JSON")
{
    const auto scene  = busyScene();
    const auto loaded = scene::fromJson (scene::toJson (scene));
    REQUIRE (loaded);
    CHECK (*loaded.state == scene);
}

TEST_CASE ("ancienne scène : les destinations communes vont aux quatre bus d'effets")
{
    const auto r = scene::fromJson (R"({"format":"console1202.scene","version":1,"master":{"fxReturnRoutes":["A2"]},"fxBuses":[{"on":true},{"routes":["B3"]}]})");
    REQUIRE (r);
    CHECK (r.state->fx[0].routes == RouteMask { false, true });
    CHECK (r.state->fx[1].routes == RouteMask { false, false, false, false, false, false, false, true });
    CHECK (r.state->fx[3].routes == RouteMask { false, true });
}

TEST_CASE ("l'affectation par défaut suit la console et Potato")
{
    const auto s = ConsoleState::makeDefault();
    for (int c = 0; c < 5; ++c)
        CHECK (s.channels[(size_t) c].strip == c);
    CHECK (s.channels[5].strip == kUnassigned);
    CHECK (s.channels[6].strip == 5);
    CHECK (s.channels[7].strip == 6);
    CHECK (s.usbReturn.strip == 7);
    auto copy = s;
    copy.sanitise();
    CHECK (copy == s);
}

TEST_CASE ("les documents invalides sont refusés avec une explication")
{
    for (const auto* text : { "", "pas du json", "[1,2]", "42", "{}", R"({"format":"autre","version":1})", R"({"format":"console1202.scene"})",
                              R"({"format":"console1202.scene","version":99})" })
    {
        const auto r = scene::fromJson (text);
        CAPTURE (text);
        CHECK_FALSE (r);
        CHECK_FALSE (r.error.empty());
    }
}

TEST_CASE ("les valeurs absurdes sont ramenées dans leur plage, les types faux ignorés")
{
    const auto r = scene::fromJson (R"({
        "format": "console1202.scene", "version": 1, "inconnu": { "x": 1 },
        "channels": [
            { "strip": 1, "gainDb": 1e30, "faderDb": -900, "pan": "gauche", "fxDb": [ -3, "x" ], "routes": [ "A1", "Z9", 4 ] },
            { "strip": 1 }, 17, { "strip": 99 }
        ],
        "master": { "mainBus": null },
        "fxBuses": [ { "rack": { "slots": [ { "type": "mystère" }, { "type": "builtin", "program": 500 } ] } } ]
    })");
    REQUIRE (r);
    const auto& s = *r.state;
    CHECK (s.channels[0].gainDb <= spec::kGainMaxDb);
    CHECK (s.channels[0].faderDb == kFaderMinDb);
    CHECK (s.channels[0].pan == 0.0f);
    CHECK (s.channels[0].fxDb[0] == -3.0f);
    CHECK (s.channels[0].routes == RouteMask { true });
    CHECK (s.channels[0].strip == 0);
    CHECK (s.channels[1].strip == kUnassigned); // déjà pris par la voie 1
    CHECK (s.channels[3].strip == kUnassigned);
    CHECK (s.master.mainBus == A1);
    REQUIRE (s.fx[0].rack.slots.size() == 1);
    CHECK (s.fx[0].rack.slots[0].program == spec::kNumPrograms - 1);
}

TEST_CASE ("une voie stéréo n'a pas les commandes d'une voie mono, et inversement")
{
    auto s = ConsoleState::makeDefault();
    s.channels[6].eqMidDb = 5.0f;
    s.channels[6].pad = true;
    s.channels[0].usbInput = true;
    s.sanitise();
    CHECK (s.channels[6].eqMidDb == 0.0f);
    CHECK_FALSE (s.channels[6].pad);
    CHECK_FALSE (s.channels[0].usbInput);
}

TEST_CASE ("un texte UTF-8 invalide n'empêche pas l'enregistrement")
{
    auto s = ConsoleState::makeDefault();
    s.channels[0].name = "Mic \xE9";
    CHECK (scene::fromJson (scene::toJson (s)));
}

TEST_CASE ("les réglages de la machine sont séparés et tolérants")
{
    AppSettings a;
    a.devices.inputs[1] = "alsa_input.usb";
    a.pluginFolders = { "/opt/vst3" };
    a.mode = MainMode::dj;
    a.studioProject = "/projets/été.c1202studio";
    const auto b = AppSettings::fromJson (a.toJson());
    CHECK (b.devices == a.devices);
    CHECK (b.pluginFolders == a.pluginFolders);
    CHECK (b.mode == MainMode::dj);
    CHECK (b.studioProject == a.studioProject);
    CHECK (AppSettings::fromJson ("{{{").mode == MainMode::mixer);
    CHECK (AppSettings::fromJson (R"({"consoleView":true})").mode == MainMode::console); // version précédente
    CHECK (AppSettings::fromJson (R"({"view":"inconnue"})").mode == MainMode::mixer);
    CHECK (scene::toJson (ConsoleState::makeDefault()).find ("alsa") == std::string::npos);
}

TEST_SUITE_END();
