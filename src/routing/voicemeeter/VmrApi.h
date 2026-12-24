// API Voicemeeter Remote officielle, sous forme de table de fonctions.
//
// La DLL VoicemeeterRemote64.dll n'est ni liée ni redistribuée : elle est chargée depuis le dossier
// d'installation de Voicemeeter, comme le recommande VB-Audio. Référence : VoicemeeterRemoteAPI.pdf
// et VoicemeeterRemote.h (https://github.com/vburel2018/Voicemeeter-SDK).
//
// Seules les fonctions documentées sont utilisées. L'API ne donne pas accès à la licence ou à
// l'activation de Voicemeeter, et l'application n'y touche pas.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#if defined(_WIN32)
 #define C1202_VMR_CALL __stdcall
#else
 #define C1202_VMR_CALL // les tests font tourner un faux Voicemeeter sur toute plateforme
#endif

namespace c1202::vmr
{
using Long = std::int32_t; // « long » de l'API = 32 bits

struct AudioInfo { Long sampleRate, samplesPerFrame; };

struct AudioBuffer
{
    Long sampleRate, numSamples, numInputs, numOutputs;
    float* read[128];
    float* write[128];
};

enum CallbackCommand : Long { starting = 1, ending = 2, change = 3, bufferIn = 10, bufferOut = 11, bufferMain = 20 };
enum CallbackMode : Long { modeInputInsert = 1, modeOutputInsert = 2 };
enum LevelType : Long { levelPostMute = 2, levelOutput = 3 };
enum Edition : Long { editionBanana = 2, editionPotato = 3 };
inline constexpr Long kLaunch64Bit = 3; // RunVoicemeeter : édition + 3 pour la version 64 bits

using AudioCallback = Long (C1202_VMR_CALL*) (void* user, Long command, void* data, Long extra);

// Les chaînes passent par les variantes « W » (UTF-16) : les noms de périphériques sont accentués.
struct Functions
{
    Long (C1202_VMR_CALL* login)() = nullptr;
    Long (C1202_VMR_CALL* logout)() = nullptr;
    Long (C1202_VMR_CALL* runVoicemeeter) (Long type) = nullptr;
    Long (C1202_VMR_CALL* getVoicemeeterType) (Long*) = nullptr;
    Long (C1202_VMR_CALL* getVoicemeeterVersion) (Long*) = nullptr;
    Long (C1202_VMR_CALL* isParametersDirty)() = nullptr;
    Long (C1202_VMR_CALL* getParameterFloat) (char* name, float*) = nullptr;
    Long (C1202_VMR_CALL* getParameterStringW) (char* name, char16_t* text512) = nullptr;
    Long (C1202_VMR_CALL* setParameterFloat) (char* name, float) = nullptr;
    Long (C1202_VMR_CALL* setParameterStringW) (char* name, char16_t* text) = nullptr;
    Long (C1202_VMR_CALL* getLevel) (Long type, Long channel, float*) = nullptr;
    Long (C1202_VMR_CALL* outputGetDeviceNumber)() = nullptr;
    Long (C1202_VMR_CALL* outputGetDeviceDescW) (Long index, Long* type, char16_t* name256, char16_t* hardwareId256) = nullptr;
    Long (C1202_VMR_CALL* inputGetDeviceNumber)() = nullptr;
    Long (C1202_VMR_CALL* inputGetDeviceDescW) (Long index, Long* type, char16_t* name256, char16_t* hardwareId256) = nullptr;
    Long (C1202_VMR_CALL* audioCallbackRegister) (Long mode, AudioCallback, void* user, char clientName[64]) = nullptr;
    Long (C1202_VMR_CALL* audioCallbackStart)() = nullptr;
    Long (C1202_VMR_CALL* audioCallbackStop)() = nullptr;
    Long (C1202_VMR_CALL* audioCallbackUnregister)() = nullptr;
};

// Accès à l'API, valable tant que l'objet existe.
class ILibrary
{
public:
    virtual ~ILibrary() = default;
    virtual const Functions& functions() const = 0;
};

// Renvoie nullptr et remplit error si Voicemeeter n'est pas installé ou si sa DLL est inutilisable.
std::unique_ptr<ILibrary> loadInstalledLibrary (std::string& error);

// Vérifications propres à Windows, en lecture seule.
struct SystemChecks
{
    bool audioServiceRunning = true;
    bool potatoInstalled = false, bananaInstalled = false; // les deux faux : on ne sait pas
};
SystemChecks runSystemChecks();
} // namespace c1202::vmr
