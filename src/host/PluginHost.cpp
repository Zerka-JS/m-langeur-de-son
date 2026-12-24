#include "PluginHost.h"

#include "HostedPlugin.h"
#include "PluginFormats.h"

namespace c1202
{
PluginHost::PluginHost (const juce::File& dataFolder)
    : knownPlugins (dataFolder.getChildFile ("plugins.xml")),
      folderScanner (knownPlugins, formats),
      loadingMarker (dataFolder.getChildFile ("plugin-en-chargement.txt"))
{
    addHostedFormats (formats);
    blockPluginThatCrashedWhileLoading();
}

void PluginHost::blockPluginThatCrashedWhileLoading()
{
    if (! loadingMarker.existsAsFile())
        return;
    juce::StringArray lines;
    loadingMarker.readLines (lines);
    loadingMarker.deleteFile();
    if (lines.size() >= 2)
        knownPlugins.store ({ lines[0], lines[1], PluginCatalog::stampOf (juce::File (lines[1])),
                              juce::String::fromUTF8 ("A fait planter l'application pendant son chargement."), {} });
}

SlotState PluginHost::slotFor (const juce::PluginDescription& d)
{
    SlotState slot;
    slot.kind   = SlotState::Kind::plugin;
    slot.plugin = { d.pluginFormatName.toStdString(), d.name.toStdString(), d.manufacturerName.toStdString(),
                    d.version.toStdString(), juce::String::toHexString (d.uniqueId).toStdString(), {}, {} };
    return slot;
}

std::shared_ptr<IRackEffect> PluginHost::loadPlugin (SlotState& slot, std::string& error)
{
    if (! loadingEnabled)
    {
        error = "Non chargé : la dernière session s'est arrêtée brutalement.";
        return nullptr;
    }
    if (slot.plugin.format == "VST" && ! kVst2Supported)
    {
        error = "Cette version de Console 1202 est compilée sans la prise en charge de VST2.";
        return nullptr;
    }
    const auto* found = knownPlugins.find (slot.plugin);
    if (found == nullptr)
    {
        error = "Introuvable sur cette machine. Installez-le, puis relancez l'analyse des plugins.";
        return nullptr;
    }
    const auto description = *found;

    // Témoin sur disque : si le plugin fait tomber l'application ici, il sera bloqué au prochain démarrage.
    loadingMarker.getParentDirectory().createDirectory();
    loadingMarker.replaceWithText (description.pluginFormatName + "\n" + description.fileOrIdentifier + "\n");
    std::shared_ptr<HostedPlugin> effect;
    juce::String message;
    try
    {
        if (auto instance = formats.createPluginInstance (description, 48000.0, 512, message))
        {
            effect = std::make_shared<HostedPlugin> (std::move (instance));
            if (! slot.pluginState.empty())
                effect->restoreState (slot.pluginState);
        }
    }
    catch (const std::exception& e)
    {
        effect.reset();
        message = juce::String::fromUTF8 (e.what());
    }
    catch (...)
    {
        effect.reset();
    }
    loadingMarker.deleteFile();

    if (effect == nullptr)
    {
        error = "Chargement refusé par le plugin." + (message.isEmpty() ? std::string() : " " + message.toStdString());
        return nullptr;
    }

    // La référence est complétée pour cette machine ; le chemin de l'autre OS est conservé.
    auto reference = slotFor (description).plugin;
    reference.windowsPath = slot.plugin.windowsPath;
    reference.linuxPath   = slot.plugin.linuxPath;
   #if JUCE_WINDOWS
    reference.windowsPath = description.fileOrIdentifier.toStdString();
   #else
    reference.linuxPath = description.fileOrIdentifier.toStdString();
   #endif
    slot.plugin = std::move (reference);
    return effect;
}
} // namespace c1202
