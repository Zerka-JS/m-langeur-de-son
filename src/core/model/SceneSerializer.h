// Scènes au format JSON, portables entre Windows et Linux.
//
// Ce qui dépend de la machine (choix des périphériques audio, dossiers de plugins) n'est
// volontairement PAS dans une scène : voir app/Settings.
#pragma once

#include "ConsoleState.h"

#include <optional>
#include <string>
#include <string_view>

namespace c1202::scene
{
inline constexpr const char* kFormatName = "console1202.scene";
inline constexpr int kFormatVersion = 1;

std::string toJson (const ConsoleState& state);

struct LoadResult
{
    std::optional<ConsoleState> state;
    std::string error; // vide si le chargement a réussi

    explicit operator bool() const noexcept { return state.has_value(); }
};

// Accepte un document incomplet (valeurs par défaut) et ignore les clés inconnues. Refuse un
// document qui n'est pas une scène ou qui vient d'une version de format plus récente.
LoadResult fromJson (std::string_view json);
} // namespace c1202::scene
