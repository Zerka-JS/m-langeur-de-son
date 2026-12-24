// Analyse des dossiers de plugins. Chaque fichier est ouvert dans un processus séparé : un plugin qui
// plante ou se fige n'emporte pas l'application, il est mis en liste noire.
#pragma once

#include "PluginCatalog.h"

#include <functional>
#include <mutex>
#include <optional>

namespace c1202
{
class PluginScanner final : private juce::Thread, private juce::AsyncUpdater
{
public:
    struct Progress
    {
        bool running = false;
        int done = 0, total = 0;
        juce::String current;
    };

    PluginScanner (PluginCatalog&, juce::AudioPluginFormatManager&);
    ~PluginScanner() override;

    // Seuls les fichiers nouveaux ou modifiés sont ouverts.
    void scan (const juce::StringArray& extraFolders);
    void cancel() { signalThreadShouldExit(); }
    Progress progress() const;

    std::function<void()> onProgress; // thread de messages
    int timeoutMs = 30000;            // par fichier
    bool systemFolders = true;        // chercher aussi là où les plugins s'installent d'ordinaire

    // À appeler au tout début du programme : si ce processus est un analyseur, il fait son travail et
    // renvoie son code de sortie.
    static std::optional<int> runChildIfRequested (const juce::StringArray& arguments);
    static constexpr const char* kChildFlag = "--scan-plugin";

private:
    void run() override;
    void handleAsyncUpdate() override;
    PluginCatalog::ScannedFile scanInChild (const juce::String& format, const juce::String& path, juce::int64 stamp);

    PluginCatalog& catalog;
    juce::AudioPluginFormatManager& formats;
    juce::StringArray folders;
    std::map<juce::String, juce::int64> knownStamps;

    mutable std::mutex mutex;
    Progress state;
    std::vector<PluginCatalog::ScannedFile> results;
    std::optional<juce::StringArray> allFiles; // rempli quand l'analyse est allée jusqu'au bout
};
} // namespace c1202
