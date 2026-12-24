#include "FakeVoicemeeter.h"

#include "core/util/Utf16.h"

#include <cstring>
#include <utility>
#include <functional>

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
    if (type != vmr::editionBanana + vmr::kLaunch64Bit && type != vmr::editionPotato + vmr::kLaunch64Bit)
        return -2;
    self().launch (type - vmr::kLaunch64Bit);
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
    copyText (std::strcmp (name, "Bus[0].device.name") == 0 ? "Haut-parleurs (Périphérique audio)" : "", out);
    return 0;
}
Long C1202_VMR_CALL setString (char* name, char16_t* text)
{
    const std::scoped_lock lock (self().mutex);
    self().strings[name] = utf16ToUtf8 (text);
    return 0;
}
Long C1202_VMR_CALL getLevel (Long type, Long channel, float* v)
{
    *v = type == vmr::levelOutput && channel == (self().edition == vmr::editionBanana ? 24 : 40) ? 0.5f : 0.0f; // B1 gauche
    return 0;
}
Long C1202_VMR_CALL oneDevice() { return 1; }
Long C1202_VMR_CALL outputDevice (Long, Long* type, char16_t* name, char16_t* id) { *type = 3; copyText ("Voicemeeter Input (été)", name); copyText ("", id); return 0; }
Long C1202_VMR_CALL inputDevice (Long, Long* type, char16_t* name, char16_t* id) { *type = 3; copyText ("Micro USB", name); copyText ("", id); return 0; }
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
                  oneDevice, outputDevice, oneDevice, inputDevice, callbackRegister, callbackStart, callbackStop, callbackUnregister };
    createParameters();
}

void FakeVoicemeeter::createParameters()
{
    const bool banana = edition == vmr::editionBanana;
    parameters.clear();
    for (int i = 0; i < (banana ? 5 : 8); ++i)
    {
        for (const std::string n : { "A1", "A2", "A3", "A4", "A5", "B1", "B2", "B3", "Gain", "Mute", "Solo" })
            if (! banana || (n != "A4" && n != "A5" && n != "B3"))
                parameters["Strip[" + std::to_string (i) + "]." + n] = {};
        parameters["Bus[" + std::to_string (i) + "].Gain"] = {};
        parameters["Bus[" + std::to_string (i) + "].Mute"] = {};
    }
    parameters["Command.Show"] = parameters["Command.Restart"] = {};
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
    if (edition.exchange (whichEdition) != whichEdition)
        createParameters();
    for (auto& [name, parameter] : parameters) // un Voicemeeter qui démarre n'a aucune écriture en attente
        parameter.staleReads = 0;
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

float FakeVoicemeeter::value (const std::string& name)
{
    const std::scoped_lock lock (mutex);
    return parameters.at (name).value;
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

void FakeVoicemeeter::runAudio (int samples, int sampleRate)
{
    const std::scoped_lock lock (mutex); // le retrait du callback attend la fin du bloc
    if (! callbackActive || callback == nullptr)
        return;
    const auto send = [&] (vmr::CallbackCommand command, auto& in, auto& out, size_t channels)
    {
        vmr::AudioBuffer b {};
        b.sampleRate = sampleRate;
        b.numSamples = samples;
        b.numInputs = b.numOutputs = (Long) channels;
        for (size_t c = 0; c < channels; ++c)
        {
            b.read[c]  = in[c].data();
            b.write[c] = out[c].data();
        }
        callback (callbackUser, command, &b, 0);
    };
    const bool banana = edition == vmr::editionBanana && ! bananaSendsAllBuffers;
    send (vmr::bufferIn, strips, stripsOut, banana ? 22 : 34);
    send (vmr::bufferOut, buses, busesOut, banana ? 40 : 64);
}
} // namespace c1202::test
