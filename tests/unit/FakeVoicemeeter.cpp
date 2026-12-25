#include "FakeVoicemeeter.h"

#include "core/util/Utf16.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace c1202::test
{
FakeVoicemeeter* FakeVoicemeeter::instance = nullptr;

namespace
{
using vmr::Long;
FakeVoicemeeter& self() { return *FakeVoicemeeter::instance; }

struct Library final : vmr::ILibrary
{
    const vmr::Functions& functions() const override { return self().functions; }
};

void copyText (const char* text, char16_t* out)
{
    const auto wide = utf8ToUtf16 (text);
    std::copy_n (wide.c_str(), wide.size() + 1, out);
}

Long C1202_VMR_CALL login() { ++self().logins; return self().running ? 0 : 1; }
Long C1202_VMR_CALL logout() { ++self().logouts; return 0; }
Long C1202_VMR_CALL run (Long type)
{
    ++self().launches;
    self().launchedType = type;
    if (type != vmr::editionPotato + vmr::launch64 && type != vmr::editionBanana + vmr::launch64)
        return -2;
    self().launch (type - vmr::launch64);
    return 0;
}
Long C1202_VMR_CALL getType (Long* t) { *t = self().edition; return self().running ? 0 : -2; }
Long C1202_VMR_CALL getVersion (Long* v) { *v = 0x03010209; return 0; }
Long C1202_VMR_CALL isDirty()
{
    auto& f = self();
    if (! f.running)
        return -2;
    const std::scoped_lock lock (f.mutex);
    return std::exchange (f.dirty, false) ? 1 : 0;
}
Long C1202_VMR_CALL getFloat (char* name, float* v)
{
    auto& f = self();
    const std::scoped_lock lock (f.mutex);
    const auto it = f.parameters.find (name);
    if (it == f.parameters.end())
        return -3;
    // Comme la vraie API, les lectures qui suivent une écriture rendent encore l'ancienne valeur.
    auto& p = it->second;
    *v = p.staleReads > 0 ? (--p.staleReads, p.previous) : p.value;
    return 0;
}
Long C1202_VMR_CALL setFloat (char* name, float v)
{
    auto& f = self();
    const std::scoped_lock lock (f.mutex);
    const auto it = f.parameters.find (name);
    if (it == f.parameters.end())
        return -3;
    auto& p = it->second;
    p.previous = p.value;
    p.value = v;
    p.staleReads = 2;
    ++p.writes;
    f.dirty = true;
    return 0;
}
Long C1202_VMR_CALL getString (char* name, char16_t* out)
{
    const std::scoped_lock lock (self().mutex);
    const auto it = self().deviceNames.find (name);
    copyText (it != self().deviceNames.end() ? it->second.c_str() : "", out);
    return 0;
}
Long C1202_VMR_CALL setString (char* name, char16_t* text)
{
    const std::scoped_lock lock (self().mutex);
    const std::string parameter = name, value = utf16ToUtf8 (text);
    self().strings[parameter] = value;
    // « Bus[0].device.wdm » choisit la carte ; l'API n'en redonne que le nom, sans le pilote.
    if (const auto at = parameter.find (".device."); at != std::string::npos)
        self().deviceNames[parameter.substr (0, at) + ".device.name"] = value;
    return 0;
}
Long C1202_VMR_CALL getLevel (Long type, Long channel, float* v)
{
    *v = type == vmr::levelOutput && channel == 40 ? 0.5f : 0.0f; // B1 gauche
    return 0;
}
Long describe (const FakeVoicemeeter::Devices& devices, Long index, Long* type, char16_t* name, char16_t* id)
{
    if (index < 0 || (size_t) index >= devices.size())
        return -1;
    *type = devices[(size_t) index].first;
    copyText (devices[(size_t) index].second.c_str(), name);
    copyText ("", id);
    return 0;
}
Long C1202_VMR_CALL outputCount() { return (Long) self().outputDevices.size(); }
Long C1202_VMR_CALL outputDevice (Long i, Long* type, char16_t* name, char16_t* id) { return describe (self().outputDevices, i, type, name, id); }
Long C1202_VMR_CALL inputCount() { return (Long) self().inputDevices.size(); }
Long C1202_VMR_CALL inputDevice (Long i, Long* type, char16_t* name, char16_t* id) { return describe (self().inputDevices, i, type, name, id); }
Long C1202_VMR_CALL callbackRegister (Long mode, vmr::AudioCallback cb, void* user, char client[64])
{
    auto& f = self();
    if (f.otherAppUsesInserts)
    {
        constexpr std::string_view other = "AutreAppli";
        client[other.copy (client, 63)] = 0;
        return 1;
    }
    if (mode != (vmr::modeInputInsert | vmr::modeOutputInsert))
        return -1;
    f.callback = cb;
    f.callbackUser = user;
    return 0;
}
Long C1202_VMR_CALL callbackStart() { ++self().starts; self().callbackActive = true; return 0; }
Long C1202_VMR_CALL callbackStop() { self().callbackActive = false; return 0; }
Long C1202_VMR_CALL callbackUnregister()
{
    auto& f = self();
    const std::scoped_lock lock (f.mutex);
    f.callbackActive = false;
    f.callback = nullptr;
    return 0;
}
} // namespace

FakeVoicemeeter::FakeVoicemeeter()
{
    instance = this;
    functions = { login, logout, run, getType, getVersion, isDirty, getFloat, getString, setFloat, setString, getLevel,
                  outputCount, outputDevice, inputCount, inputDevice, callbackRegister, callbackStart, callbackStop, callbackUnregister };
    addParameters (vmr::editionPotato);
}

// Une édition ne connaît que ses propres paramètres. Les valeurs déjà posées par un test sont gardées.
void FakeVoicemeeter::addParameters (int whichEdition)
{
    const bool banana  = whichEdition == vmr::editionBanana;
    const int count    = banana ? 5 : 8, outputs = banana ? 3 : 5;
    const auto before  = std::exchange (parameters, {});
    const auto add     = [&] (const std::string& name, float value = 0.0f)
    {
        const auto it    = before.find (name);
        parameters[name] = it != before.end() ? it->second : Parameter { value };
    };
    for (int i = 0; i < count; ++i)
    {
        const auto strip = "Strip[" + std::to_string (i) + "].", bus = "Bus[" + std::to_string (i) + "].";
        for (const auto* n : { "Gain", "Mute", "Solo" })
            add (strip + n);
        for (int b = 0; b < count; ++b)
            add (strip + (b < outputs ? "A" + std::to_string (b + 1) : "B" + std::to_string (b - outputs + 1)));
        add (bus + "Gain");
        add (bus + "Mute");
        add (bus + "EQ.on");
        for (int c = 0; c < 8; ++c)
            add (bus + "EQ.channel[" + std::to_string (c) + "].Delay");
        if (i < outputs)
            add ("Option.delay[" + std::to_string (i) + "]");
    }
    add ("Option.buffer.mme", 1024.0f);
    add ("Option.buffer.wdm", 512.0f);
    add ("Option.buffer.ks", 512.0f);
    add ("Option.buffer.asio", 0.0f);
    add ("Option.mode.exclusif");
    add ("Option.mode.swift");
    add ("Command.Show");
    add ("Command.Restart");
}

FakeVoicemeeter::~FakeVoicemeeter() { instance = nullptr; }

std::function<std::unique_ptr<vmr::ILibrary> (std::string&)> FakeVoicemeeter::loader()
{
    return [this] (std::string& error) -> std::unique_ptr<vmr::ILibrary>
    {
        if (installed)
            return std::make_unique<Library>();
        error = "Voicemeeter n'est pas installé.";
        return nullptr;
    };
}

void FakeVoicemeeter::launch (int whichEdition)
{
    const std::scoped_lock lock (mutex);
    edition = whichEdition;
    addParameters (whichEdition);
    dirty   = true;
    running = true;
}

void FakeVoicemeeter::quit()
{
    const std::scoped_lock lock (mutex);
    running = false;
    callbackActive = false;
    callback = nullptr;
}

void FakeVoicemeeter::userChanges (const std::string& name, float v)
{
    const std::scoped_lock lock (mutex);
    parameters.at (name).value = v;
    parameters.at (name).staleReads = 0;
    dirty = true;
}

void FakeVoicemeeter::choosesDevice (const std::string& stripOrBus, const std::string& name)
{
    const std::scoped_lock lock (mutex);
    deviceNames[stripOrBus + ".device.name"] = name;
    dirty = true;
}

float FakeVoicemeeter::value (const std::string& name)
{
    const std::scoped_lock lock (mutex);
    return parameters.at (name).value;
}

bool FakeVoicemeeter::has (const std::string& name)
{
    const std::scoped_lock lock (mutex);
    return parameters.contains (name);
}

int FakeVoicemeeter::writeCount (const std::string& name)
{
    const std::scoped_lock lock (mutex);
    return parameters.at (name).writes;
}

void FakeVoicemeeter::sendCommand (vmr::CallbackCommand command)
{
    const std::scoped_lock lock (mutex);
    if (callback != nullptr)
        callback (callbackUser, command, nullptr, 0);
}

void FakeVoicemeeter::runAudio (int samples, int sampleRate) { passBlock (samples, sampleRate, false); }
void FakeVoicemeeter::runMixedAudio (int samples, int sampleRate) { passBlock (samples, sampleRate, true); }

// Les numéros de canaux viennent de la documentation, et non de VoicemeeterLayout que l'on teste.
void FakeVoicemeeter::mixStrips (int samples)
{
    const std::vector<std::pair<int, int>> channels = edition == vmr::editionBanana
        ? std::vector<std::pair<int, int>> { { 0, 2 }, { 2, 2 }, { 4, 2 }, { 6, 8 }, { 14, 8 } }
        : std::vector<std::pair<int, int>> { { 0, 2 }, { 2, 2 }, { 4, 2 }, { 6, 2 }, { 8, 2 }, { 10, 8 }, { 18, 8 }, { 26, 8 } };
    const size_t physical = edition == vmr::editionBanana ? 3 : 5;
    const auto read = [this] (size_t strip, const std::string& name) { return parameters.at ("Strip[" + std::to_string (strip) + "]." + name).value; };

    for (auto& bus : buses)
        std::fill (bus.begin(), bus.end(), 0.0f);
    bool anySolo = false;
    for (size_t s = 0; s < channels.size(); ++s)
        anySolo = anySolo || read (s, "Solo") > 0.5f;
    for (size_t s = 0; s < channels.size(); ++s)
    {
        if (read (s, "Mute") > 0.5f || (anySolo && read (s, "Solo") < 0.5f))
            continue;
        const float gain = std::pow (10.0f, read (s, "Gain") / 20.0f);
        for (size_t b = 0; b < channels.size(); ++b)
            if (read (s, b < physical ? "A" + std::to_string (b + 1) : "B" + std::to_string (b - physical + 1)) > 0.5f)
                for (int c = 0; c < channels[s].second; ++c)
                    for (size_t i = 0; i < (size_t) samples; ++i)
                        buses[b * 8 + (size_t) c][i] += gain * stripsOut[(size_t) (channels[s].first + c)][i];
    }
}

void FakeVoicemeeter::passBlock (int samples, int sampleRate, bool mixing)
{
    const std::scoped_lock lock (mutex); // le retrait du callback attend la fin du bloc
    if (! callbackActive || callback == nullptr)
        return;
    const auto send = [&] (vmr::CallbackCommand command, auto& in, auto& out)
    {
        vmr::AudioBuffer b {};
        b.sampleRate = sampleRate;
        b.numSamples = samples;
        b.numInputs = b.numOutputs = (Long) in.size();
        for (size_t c = 0; c < in.size(); ++c)
        {
            b.read[c]  = in[c].data();
            b.write[c] = out[c].data();
        }
        callback (callbackUser, command, &b, 0);
    };
    send (vmr::bufferIn, strips, stripsOut);
    if (mixing)
        mixStrips (samples);
    send (vmr::bufferOut, buses, busesOut);
}
} // namespace c1202::test
