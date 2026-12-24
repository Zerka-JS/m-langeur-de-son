// Façade de l'hébergement VST : catalogue, analyse et chargement.
#pragma once

#include "PluginCatalog.h"
#include "PluginScanner.h"
#include "control/ConsoleController.h"

namespace c1202
{
class PluginHost final : public IPluginLoader
{
public:
    // dataFolder : cache du catalogue et témoin de chargement.
    explicit PluginHost (const juce::File& dataFolder);

    std::shared_ptr<IRackEffect> loadPlugin (SlotState&, std::string& error) override;

    PluginCatalog& catalog() noexcept { return knownPlugins; }
    PluginScanner& scanner() noexcept { return folderScanner; }

    static SlotState slotFor (const juce::PluginDescription&);

    // Après un arrêt brutal, la session peut être rouverte sans charger aucun plugin.
    void setLoadingEnabled (bool shouldLoad) { loadingEnabled = shouldLoad; }

private:
    void blockPluginThatCrashedWhileLoading();

    juce::AudioPluginFormatManager formats;
    PluginCatalog knownPlugins;
    PluginScanner folderScanner;
    juce::File loadingMarker;
    bool loadingEnabled = true;
};
} // namespace c1202
