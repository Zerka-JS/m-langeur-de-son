// Où se trouvent, dans chaque édition de Voicemeeter, les huit voies et les huit bus de la console.
// Source : VoicemeeterRemote.h, « STRIP/BUS INDEX ASSIGNMENT » et « AUDIO BUFFER for VBVMR_CBCOMMAND_... ».
#pragma once

#include "VmrApi.h"
#include "routing/RouterTypes.h"

namespace c1202
{
struct VoicemeeterLayout
{
    static constexpr int kAbsent = -1, kBusWidth = 8, kVirtualWidth = 8;

    vmr::Long edition;
    const char* name;
    std::array<int, kNumStrips> strip;        // numéro dans l'API : Strip[n]
    std::array<int, kNumStrips> firstChannel; // dans les blocs de l'insert d'entrée
    std::array<int, kNumBuses> bus;           // numéro dans l'API : Bus[n] ; chaque bus a 8 canaux
    int inputChannels, outputChannels;

    bool hasStrip (size_t s) const noexcept { return strip[s] != kAbsent; }
    bool hasBus (size_t b) const noexcept { return bus[b] != kAbsent; }
    int busChannel (size_t b) const noexcept { return bus[b] * kBusWidth; }
    static constexpr int stripWidth (size_t s) noexcept { return (int) s < kNumHardwareStrips ? 2 : kVirtualWidth; }

    RouterLayout forRouter() const
    {
        RouterLayout r;
        for (size_t s = 0; s < strip.size(); ++s)
            r.strips[s] = hasStrip (s);
        for (size_t b = 0; b < bus.size(); ++b)
            r.buses[b] = hasBus (b);
        return r;
    }

    // Nul si l'édition ne convient pas : Voicemeeter Standard n'a que trois voies et deux bus.
    static const VoicemeeterLayout* find (vmr::Long edition) noexcept;
};

// Dans l'ordre : entrées 1 à 5, VAIO, AUX, VAIO 3 ; puis A1 à A5, B1 à B3.
inline constexpr VoicemeeterLayout kPotatoLayout {
    vmr::editionPotato, "Voicemeeter Potato",
    { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 2, 4, 6, 8, 10, 18, 26 },
    { 0, 1, 2, 3, 4, 5, 6, 7 }, 34, 64
};
inline constexpr VoicemeeterLayout kBananaLayout {
    vmr::editionBanana, "Voicemeeter Banana",
    { 0, 1, 2, -1, -1, 3, 4, -1 }, { 0, 2, 4, -1, -1, 6, 14, -1 },
    { 0, 1, 2, -1, -1, 3, 4, -1 }, 22, 40
};

inline const VoicemeeterLayout* VoicemeeterLayout::find (vmr::Long edition) noexcept
{
    return edition == kPotatoLayout.edition ? &kPotatoLayout : edition == kBananaLayout.edition ? &kBananaLayout : nullptr;
}
} // namespace c1202
