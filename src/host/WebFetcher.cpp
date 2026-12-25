#include "WebFetcher.h"

#include <juce_core/juce_core.h>

namespace c1202
{
namespace
{
class WebFetcher final : public IWebFetcher
{
public:
    std::optional<std::string> get (const std::string& url, std::size_t maxBytes, std::string& error) override
    {
        // Un serveur débordé ou limité se rétablit souvent dans la seconde : on insiste un peu.
        for (const int pauseMs : { 500, 2000, 0 })
        {
            int status = 0;
            auto text  = tryOnce (url, maxBytes, error, status);
            if (text || pauseMs == 0 || ! (status == 429 || status >= 500))
                return text;
            std::unique_lock lock (mutex);
            if (stopping.wait_for (lock, std::chrono::milliseconds (pauseMs), [this] { return cancelled.load(); }))
                break;
        }
        return std::nullopt;
    }

    void cancel() override
    {
        const std::scoped_lock lock (mutex);
        cancelled.store (true);
        stopping.notify_all();
        if (active != nullptr)
            active->cancel();
    }

private:
    std::optional<std::string> tryOnce (const std::string& url, std::size_t maxBytes, std::string& error, int& status)
    {
        const auto fail = [&error] (const juce::String& text) { error = text.toStdString(); return std::nullopt; };
       #if JUCE_LINUX && JUCE_USE_CURL
        static const bool available = juce::DynamicLibrary().open ("libcurl.so.4") || juce::DynamicLibrary().open ("libcurl-gnutls.so.4");
        if (! available) // JUCE la charge sans vérifier
            return fail (juce::String::fromUTF8 ("libcurl n'est pas installée."));
       #endif

        juce::WebInputStream stream (juce::URL::createWithoutParsing (juce::String::fromUTF8 (url.c_str())), false);
        stream.withConnectionTimeout (15000).withNumRedirectsToFollow (3);
        const Current current (*this, stream);
        if (cancelled.load() || ! stream.connect (nullptr) || stream.isError())
            return fail (juce::String::fromUTF8 ("Pas de réponse : vérifiez votre connexion à Internet."));
        if (status = stream.getStatusCode(); status != 200)
            return fail (juce::String::fromUTF8 ("Le serveur a répondu par une erreur ") + juce::String (status) + ".");

        const auto expected = stream.getTotalLength();
        std::string text;
        std::array<char, 16384> part;
        while (! cancelled.load() && ! stream.isExhausted())
        {
            const int count = stream.read (part.data(), (int) part.size());
            if (count <= 0)
                break;
            if (text.size() + (std::size_t) count > maxBytes)
                return fail (juce::String::fromUTF8 ("Fichier trop volumineux."));
            text.append (part.data(), (std::size_t) count);
        }
        if (cancelled.load() || (expected >= 0 && (juce::int64) text.size() < expected))
            return fail (juce::String::fromUTF8 ("Téléchargement interrompu."));
        return text;
    }

    // Le flux en cours, pour que cancel() ne touche jamais à un flux détruit.
    struct Current
    {
        Current (WebFetcher& o, juce::WebInputStream& s) : owner (o) { const std::scoped_lock lock (o.mutex); o.active = &s; }
        ~Current() { const std::scoped_lock lock (owner.mutex); owner.active = nullptr; }
        WebFetcher& owner;
    };

    std::mutex mutex;
    std::condition_variable stopping;
    juce::WebInputStream* active = nullptr;
    std::atomic<bool> cancelled { false };
};
} // namespace

std::unique_ptr<IWebFetcher> createWebFetcher() { return std::make_unique<WebFetcher>(); }
} // namespace c1202
