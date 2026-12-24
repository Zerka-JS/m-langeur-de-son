#include "ConsoleState.h"

#include "core/util/FaderTaper.h"

#include <algorithm>
#include <cmath>

namespace c1202
{
ConsoleState ConsoleState::makeDefault()
{
    ConsoleState s;
    s.sceneName = "Init";

    constexpr std::array<int, spec::kNumChannels> strips { 0, 1, 2, 3, 4, kUnassigned, 5, 6 };
    for (int c = 0; c < spec::kNumChannels; ++c)
    {
        auto& channel = s.channels[(size_t) c];
        channel.name  = std::string ("CH ") + spec::kChannelNames[(size_t) c];
        channel.strip = strips[(size_t) c];
    }

    // L'effet interne d'origine : premier slot du premier bus FX.
    s.fx[0].rack.slots.push_back (SlotState {});
    return s;
}

namespace
{
float clean (float value, float low, float high, float fallback)
{
    return std::isfinite (value) ? std::clamp (value, low, high) : fallback;
}

float cleanSend (float db) { return clean (db, kOffDb, 10.0f, kOffDb); }
float cleanFader (float db) { return clean (db, kFaderMinDb, kFaderMaxDb, 0.0f); }
int cleanBus (int bus, int fallback) { return bus >= kUnassigned && bus < kNumBuses ? bus : fallback; }

void cleanRack (RackState& rack)
{
    for (auto& slot : rack.slots)
    {
        slot.wet       = clean (slot.wet, 0.0f, 1.0f, 1.0f);
        slot.parameter = clean (slot.parameter, 0.0f, 1.0f, 0.5f);
        slot.program   = std::clamp (slot.program, 0, spec::kNumPrograms - 1);
    }
}
} // namespace

void ConsoleState::sanitise()
{
    // Un strip ne peut alimenter qu'une seule destination : la première qui le demande le garde.
    std::array<bool, kNumStrips> taken {};
    const auto claim = [&taken] (int& strip)
    {
        if (strip < 0 || strip >= kNumStrips || taken[(size_t) strip])
            strip = kUnassigned;
        else
            taken[(size_t) strip] = true;
    };

    for (int c = 0; c < spec::kNumChannels; ++c)
    {
        auto& ch = channels[(size_t) c];
        claim (ch.strip);

        ch.gainDb   = clean (ch.gainDb, spec::kGainMinDb, spec::kGainMaxDb, spec::kGainDefaultDb);
        ch.eqHighDb = clean (ch.eqHighDb, -spec::kEqRangeDb, spec::kEqRangeDb, 0.0f);
        ch.eqMidDb  = clean (ch.eqMidDb, -spec::kEqRangeDb, spec::kEqRangeDb, 0.0f);
        ch.eqLowDb  = clean (ch.eqLowDb, -spec::kEqRangeDb, spec::kEqRangeDb, 0.0f);
        ch.auxDb    = cleanSend (ch.auxDb);
        for (auto& send : ch.fxDb)
            send = cleanSend (send);
        ch.pan      = clean (ch.pan, -1.0f, 1.0f, 0.0f);
        ch.faderDb  = cleanFader (ch.faderDb);

        // Commandes absentes de la tranche physique correspondante.
        if (spec::isStereoChannel (c))
        {
            ch.eqMidDb = 0.0f;
            ch.pad = ch.lowCut = false;
        }
        else
        {
            ch.usbInput = false;
        }

        cleanRack (ch.preFaderInsert);
        cleanRack (ch.postFaderInsert);
    }

    claim (usbReturn.strip);
    usbReturn.gainDb = cleanFader (usbReturn.gainDb);
    cleanRack (usbReturn.insert);

    for (auto& bus : fx)
    {
        bus.sendDb        = cleanSend (bus.sendDb);
        bus.returnToMixDb = clean (bus.returnToMixDb, kOffDb, kFaderMaxDb, kOffDb); // un fader dans le mixeur
        bus.returnToAuxDb = cleanSend (bus.returnToAuxDb);
        cleanRack (bus.rack);
    }

    for (auto& bus : buses)
        bus.gainDb = cleanFader (bus.gainDb);

    master.auxSendDb  = cleanSend (master.auxSendDb);
    master.mainBus    = cleanBus (master.mainBus, A1);
    if (master.mainBus == kUnassigned)
        master.mainBus = A1; // le fader général doit toujours piloter un bus
    master.monitorBus = cleanBus (master.monitorBus, A2);
    master.auxBus     = cleanBus (master.auxBus, A3);
    cleanRack (master.insert);
}
} // namespace c1202
