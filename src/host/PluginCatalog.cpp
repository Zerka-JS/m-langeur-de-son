#include "PluginCatalog.h"

namespace c1202
{
PluginCatalog::PluginCatalog (juce::File storageFile) : storage (std::move (storageFile)) { load(); }

std::vector<juce::PluginDescription> PluginCatalog::plugins() const
{
    std::vector<juce::PluginDescription> all;
    for (const auto& [path, file] : files)
        all.insert (all.end(), file.plugins.begin(), file.plugins.end());
    std::sort (all.begin(), all.end(), [] (const auto& a, const auto& b) { return a.name.compareNatural (b.name) < 0; });
    return all;
}

std::vector<PluginCatalog::ScannedFile> PluginCatalog::blocked() const
{
    std::vector<ScannedFile> all;
    for (const auto& [path, file] : files)
        if (file.problem.isNotEmpty())
            all.push_back (file);
    return all;
}

const juce::PluginDescription* PluginCatalog::find (const PluginReference& wanted) const
{
   #if JUCE_WINDOWS
    const auto& lastPath = wanted.windowsPath;
   #else
    const auto& lastPath = wanted.linuxPath;
   #endif

    const juce::PluginDescription* best = nullptr;
    int bestScore = 0;
    for (const auto& [path, file] : files)
        for (const auto& p : file.plugins)
        {
            const bool sameId   = ! wanted.uid.empty() && juce::String::toHexString (p.uniqueId) == juce::String (wanted.uid);
            const bool sameName = p.name == juce::String::fromUTF8 (wanted.name.c_str())
                                && p.manufacturerName == juce::String::fromUTF8 (wanted.manufacturer.c_str());
            const bool sameFormat = p.pluginFormatName == juce::String (wanted.format);
            // Le format d'origine n'est exigé que pour l'identifiant : un plugin livré en VST2 sur un
            // OS et en VST3 sur l'autre est retrouvé par son nom, mais son état ne sera pas compatible.
            int score = sameId && sameFormat ? 4 : sameName && sameFormat ? 2 : 0;
            if (score > 0 && path == juce::String::fromUTF8 (lastPath.c_str()))
                ++score;
            if (score > bestScore)
            {
                best      = &p;
                bestScore = score;
            }
        }
    return best;
}

void PluginCatalog::store (ScannedFile file)
{
    files[file.path] = std::move (file);
    save();
}

void PluginCatalog::forgetFilesNotIn (const juce::StringArray& paths)
{
    if (std::erase_if (files, [&] (const auto& entry) { return ! paths.contains (entry.first); }) > 0)
        save();
}

void PluginCatalog::unblockAll()
{
    std::erase_if (files, [] (const auto& entry) { return entry.second.problem.isNotEmpty(); });
    save();
}

std::map<juce::String, juce::int64> PluginCatalog::stamps() const
{
    std::map<juce::String, juce::int64> result;
    for (const auto& [path, file] : files)
        result[path] = file.stamp;
    return result;
}

juce::int64 PluginCatalog::stampOf (const juce::File& file)
{
    // Un .vst3 est souvent un dossier, dont la date ne bouge pas quand le binaire est remplacé.
    auto stamp = file.getLastModificationTime().toMilliseconds();
    if (file.isDirectory())
        for (const auto& child : file.findChildFiles (juce::File::findFiles, true))
            stamp = std::max (stamp, child.getLastModificationTime().toMilliseconds());
    return stamp;
}

void PluginCatalog::load()
{
    const auto xml = juce::parseXML (storage);
    if (xml == nullptr || ! xml->hasTagName ("PLUGIN_CATALOG"))
        return;
    for (const auto* node : xml->getChildWithTagNameIterator ("FILE"))
    {
        ScannedFile file { node->getStringAttribute ("format"), node->getStringAttribute ("path"),
                           node->getStringAttribute ("stamp").getLargeIntValue(), node->getStringAttribute ("problem"), {} };
        for (const auto* child : node->getChildIterator())
            if (juce::PluginDescription d; d.loadFromXml (*child))
                file.plugins.push_back (d);
        files[file.path] = std::move (file);
    }
}

void PluginCatalog::save() const
{
    juce::XmlElement xml ("PLUGIN_CATALOG");
    for (const auto& [path, file] : files)
    {
        auto* node = xml.createNewChildElement ("FILE");
        node->setAttribute ("format", file.format);
        node->setAttribute ("path", path);
        node->setAttribute ("stamp", juce::String (file.stamp));
        if (file.problem.isNotEmpty())
            node->setAttribute ("problem", file.problem);
        for (const auto& p : file.plugins)
            node->addChildElement (p.createXml().release());
    }
    storage.getParentDirectory().createDirectory();
    xml.writeTo (storage); // passe par un fichier temporaire : jamais de catalogue à moitié écrit
}
} // namespace c1202
