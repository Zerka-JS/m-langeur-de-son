#include "PluginScanner.h"

#include "PluginFormats.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace c1202
{
PluginScanner::PluginScanner (PluginCatalog& c, juce::AudioPluginFormatManager& f)
    : juce::Thread ("Analyse des plugins"), catalog (c), formats (f) {}

PluginScanner::~PluginScanner()
{
    stopThread (5000);
    cancelPendingUpdate();
}

void PluginScanner::scan (const juce::StringArray& extraFolders)
{
    if (isThreadRunning())
        return;
    folders     = extraFolders;
    knownStamps = catalog.stamps();
    {
        const std::scoped_lock lock (mutex);
        state = { true, 0, 0, {} };
    }
    startThread (juce::Thread::Priority::low);
}

PluginScanner::Progress PluginScanner::progress() const
{
    const std::scoped_lock lock (mutex);
    return state;
}

void PluginScanner::run()
{
    // 1. Inventaire. Il porte sur tous les fichiers, pour repérer aussi les plugins désinstallés.
    struct Candidate { juce::String format, path; juce::int64 stamp; };
    std::vector<Candidate> toScan;
    juce::StringArray found;
    for (auto* format : formats.getFormats())
    {
        auto paths = systemFolders ? format->getDefaultLocationsToSearch() : juce::FileSearchPath();
        for (const auto& folder : folders)
            paths.addIfNotAlreadyThere (juce::File (folder));
        for (const auto& path : format->searchPathsForPlugins (paths, true, false))
        {
            found.addIfNotAlreadyThere (path);
            const auto stamp = PluginCatalog::stampOf (juce::File (path));
            const auto known = knownStamps.find (path);
            if (known == knownStamps.end() || known->second != stamp)
                toScan.push_back ({ format->getName(), path, stamp });
        }
    }

    // 2. Analyse, un fichier à la fois : certains plugins supportent mal d'être ouverts en parallèle.
    for (size_t i = 0; i < toScan.size() && ! threadShouldExit(); ++i)
    {
        const auto& c = toScan[i];
        {
            const std::scoped_lock lock (mutex);
            state = { true, (int) i, (int) toScan.size(), juce::File (c.path).getFileName() };
        }
        triggerAsyncUpdate();
        auto result = scanInChild (c.format, c.path, c.stamp);
        if (threadShouldExit())
            break; // interrompu : ce fichier sera repris la prochaine fois
        const std::scoped_lock lock (mutex);
        results.push_back (std::move (result));
    }

    const std::scoped_lock lock (mutex);
    if (! threadShouldExit())
        allFiles = found;
    state = { false, state.total, state.total, {} };
    triggerAsyncUpdate();
}

PluginCatalog::ScannedFile PluginScanner::scanInChild (const juce::String& format, const juce::String& path, juce::int64 stamp)
{
    PluginCatalog::ScannedFile file { format, path, stamp, {}, {} };

    // Le résultat passe par un fichier : beaucoup de plugins écrivent n'importe quoi sur la sortie standard.
    const juce::TemporaryFile output (".xml");
    juce::ChildProcess child;
    const auto self = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
    if (! child.start ({ self, kChildFlag, format, path, output.getFile().getFullPathName() }, 0))
    {
        file.problem = juce::String::fromUTF8 ("Analyse impossible : le processus d'analyse n'a pas démarré.");
        file.stamp   = 0; // à réessayer
        return file;
    }

    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (child.isRunning() && ! threadShouldExit() && juce::Time::getMillisecondCounter() < deadline)
        wait (20);
    if (child.isRunning())
    {
        child.kill();
        file.problem = juce::String::fromUTF8 ("Ne répond pas pendant l'analyse.");
        return file;
    }

    const auto xml = juce::parseXML (output.getFile());
    if (xml == nullptr)
    {
        file.problem = juce::String::fromUTF8 ("A planté pendant l'analyse.");
        return file;
    }
    for (const auto* node : xml->getChildIterator())
        if (juce::PluginDescription d; d.loadFromXml (*node))
            file.plugins.push_back (d);
    if (file.plugins.empty())
        file.problem = juce::String::fromUTF8 ("Aucun plugin utilisable dans ce fichier (autre architecture, ou dépendance manquante).");
    return file;
}

void PluginScanner::handleAsyncUpdate()
{
    std::vector<PluginCatalog::ScannedFile> ready;
    std::optional<juce::StringArray> inventory;
    {
        const std::scoped_lock lock (mutex);
        ready.swap (results);
        inventory.swap (allFiles);
    }
    for (auto& r : ready)
        catalog.store (std::move (r));
    if (inventory)
        catalog.forgetFilesNotIn (*inventory);
    if (onProgress)
        onProgress();
}

// --- Dans le processus enfant ---------------------------------------------------------------
std::optional<int> PluginScanner::runChildIfRequested (const juce::StringArray& arguments)
{
    const int flag = arguments.indexOf (kChildFlag);
    if (flag < 0)
        return std::nullopt;
    if (flag + 3 >= arguments.size())
        return 2;

   #if JUCE_WINDOWS
    // Un plantage doit rendre la main tout de suite, sans fenêtre « a cessé de fonctionner ».
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   #endif

    const juce::ScopedJuceInitialiser_GUI juceRuntime;
    juce::AudioPluginFormatManager manager;
    addHostedFormats (manager);
    for (auto* format : manager.getFormats())
        if (format->getName() == arguments[flag + 1])
        {
            juce::OwnedArray<juce::PluginDescription> found;
            format->findAllTypesForFile (found, arguments[flag + 2]);
            juce::XmlElement xml ("SCAN");
            for (const auto* d : found)
                xml.addChildElement (d->createXml().release());
            return xml.writeTo (juce::File (arguments[flag + 3])) ? 0 : 3;
        }
    return 4;
}
} // namespace c1202
