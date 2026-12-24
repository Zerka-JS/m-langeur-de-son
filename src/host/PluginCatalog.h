// Catalogue des plugins connus de cette machine : métadonnées en cache et liste noire.
// Sur le thread de messages uniquement ; l'analyseur lui remet ses résultats.
#pragma once

#include "core/model/ConsoleState.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <map>
#include <vector>

namespace c1202
{
class PluginCatalog
{
public:
    // Un fichier déjà analysé. S'il a été bloqué ou ne contient aucun plugin, `problem` dit pourquoi.
    struct ScannedFile
    {
        juce::String format, path;
        juce::int64 stamp = 0; // date du fichier lors de l'analyse : s'il change, on réessaie
        juce::String problem;
        std::vector<juce::PluginDescription> plugins;
    };

    explicit PluginCatalog (juce::File storageFile);

    std::vector<juce::PluginDescription> plugins() const; // triés par nom
    std::vector<ScannedFile> blocked() const;

    // Retrouve un plugin d'une scène, même créée sur l'autre OS : identifiant, sinon nom et fabricant.
    const juce::PluginDescription* find (const PluginReference&) const;

    void store (ScannedFile);
    void forgetFilesNotIn (const juce::StringArray& paths); // plugins désinstallés
    void unblockAll();                                      // seront réessayés à la prochaine analyse

    std::map<juce::String, juce::int64> stamps() const; // chemin -> date connue
    static juce::int64 stampOf (const juce::File&);

private:
    void load();
    void save() const;

    juce::File storage;
    std::map<juce::String, ScannedFile> files; // par chemin
};
} // namespace c1202
