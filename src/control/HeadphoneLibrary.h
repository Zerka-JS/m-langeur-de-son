// Corrections de casques mesurées par le projet AutoEq (github.com/jaakkopasanen/AutoEq, licence MIT) : des
// milliers de casques et d'écouteurs. La liste est téléchargée et gardée une semaine ; hors ligne, l'ancienne
// sert encore. Seul le profil choisi est téléchargé.
#pragma once

#include "core/dsp/ParametricEq.h"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace c1202
{
// Téléchargement, séparé pour que cette couche, et ses tests, ignorent JUCE et le réseau.
class IWebFetcher
{
public:
    virtual ~IWebFetcher() = default;
    // Bloque jusqu'à la réponse. Vide en cas d'échec, `error` dit pourquoi.
    virtual std::optional<std::string> get (const std::string& url, std::size_t maxBytes, std::string& error) = 0;
    virtual void cancel() = 0; // d'un autre thread : interrompt get(), pour de bon
};

struct Headphone
{
    std::string name;   // « Sennheiser HD 600 »
    std::string source; // qui l'a mesuré : oratory1990, crinacle...
    std::string rig;    // sur quel banc de mesure, si la source en a plusieurs
    std::string path;   // dossier dans la base, encodé pour une adresse

    bool operator== (const Headphone&) const = default;
    std::string title() const { return name + " (" + source + ")"; }
    bool isInEar() const { return path.find ("in-ear") != std::string::npos; }
};

class HeadphoneLibrary
{
public:
    static constexpr const char* kBaseUrl = "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/";

    HeadphoneLibrary (std::unique_ptr<IWebFetcher>, std::string cacheFile);
    ~HeadphoneLibrary();

    // Tout revient aussitôt : le réseau reste dans un autre thread.
    enum class State { idle, loading, ready, failed };
    void load(); // relance après un échec, sinon sans effet
    State state() const;
    std::string error() const;
    std::size_t size() const;
    // Tous les mots doivent s'y trouver. Le nom exact d'abord, puis les mots en début de mot : « 600 » donne
    // HD 600 avant K1600 ; à nom égal, les mesures les plus fiables.
    std::vector<Headphone> search (std::string_view query, std::size_t limit = 60) const;

    // Le dernier demandé l'emporte.
    void download (const Headphone&);
    bool isDownloading() const;
    struct Result { Headphone headphone; std::optional<EqSettings> eq; std::string message; };
    std::optional<Result> takeResult(); // une seule fois

    static std::vector<Headphone> parseIndex (std::string_view markdown);
    static std::string profileUrl (const Headphone&);

private:
    void run (std::stop_token);
    std::vector<Headphone> readIndex (std::string& error);

    const std::unique_ptr<IWebFetcher> web;
    const std::string cache;

    mutable std::mutex mutex;
    std::condition_variable_any wake;
    State now = State::idle;
    std::string problem;
    std::vector<Headphone> headphones;
    std::optional<Headphone> wanted;
    bool downloading = false;
    std::optional<Result> result;
    std::jthread worker;
};
} // namespace c1202
