// Téléchargement réel, d'abord depuis un petit serveur local, puis, à la demande, depuis la vraie base AutoEq.
#include <doctest/doctest.h>

#include "host/WebFetcher.h"

#include <juce_core/juce_core.h>

using namespace c1202;

namespace
{
// Répond à une requête par connexion, comme HTTP 1.0. Garde la première ligne reçue.
class Server
{
public:
    Server()
    {
        REQUIRE (listener.createListener (0, "127.0.0.1"));
        worker = std::jthread ([this] (std::stop_token token)
        {
            while (! token.stop_requested())
            {
                if (listener.waitUntilReady (true, 50) != 1)
                    continue;
                const std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
                if (client == nullptr)
                    continue;
                std::string request;
                char c = 0;
                while (! request.ends_with ("\r\n\r\n") && client->waitUntilReady (true, 2000) == 1 && client->read (&c, 1, true) == 1)
                    request += c;
                const auto path = request.substr (0, request.find ("\r\n"));
                int visit = 0;
                { const std::scoped_lock lock (mutex); lastRequest = path; visit = ++visits[path]; }
                std::string reply;
                if (path.find ("/muet") != std::string::npos)
                {
                    while (! token.stop_requested())
                        std::this_thread::sleep_for (std::chrono::milliseconds (10));
                    continue;
                }
                if (path.find ("/absent") != std::string::npos)
                    reply = "HTTP/1.0 404 Not Found\r\nContent-Length: 2\r\n\r\nxx";
                else if (path.find ("/deborde") != std::string::npos || (path.find ("/reprend") != std::string::npos && visit <= 2))
                    reply = "HTTP/1.0 503 Service Unavailable\r\nContent-Length: 2\r\n\r\nxx";
                else if (path.find ("/coupe") != std::string::npos)
                    reply = "HTTP/1.0 200 OK\r\nContent-Length: 500\r\n\r\ndebut";
                else
                    reply = "HTTP/1.0 200 OK\r\nContent-Length: " + std::to_string (body.size()) + "\r\n\r\n" + body;
                client->write (reply.data(), (int) reply.size());
            }
        });
    }
    ~Server() { worker.request_stop(); }
    std::string url (const char* path) const { return "http://127.0.0.1:" + std::to_string (listener.getBoundPort()) + path; }
    int count (const std::string& path) { const std::scoped_lock lock (mutex); int n = 0; for (const auto& [line, times] : visits) if (line.find (path) != std::string::npos) n += times; return n; }
    std::string last() { const std::scoped_lock lock (mutex); return lastRequest; }

    const std::string body = std::string (50000, 'a') + "\nété";

private:
    juce::StreamingSocket listener;
    std::mutex mutex;
    std::string lastRequest;
    std::map<std::string, int> visits;
    std::jthread worker;
};
} // namespace

TEST_CASE ("téléchargement : adresse intacte, erreurs et limites")
{
    Server server;
    const auto web = createWebFetcher();
    std::string error;
    CHECK (web->get (server.url ("/A%20B%20%28c%29%26d.txt"), 1 << 20, error) == server.body);
    CHECK (server.last().starts_with ("GET /A%20B%20%28c%29%26d.txt HTTP/1."));

    CHECK_FALSE (web->get (server.url ("/absent"), 1 << 20, error).has_value());
    CHECK (error.find ("404") != std::string::npos);
    CHECK_FALSE (web->get (server.url ("/gros"), 1000, error).has_value());
    CHECK (error.find ("volumineux") != std::string::npos);
    CHECK_FALSE (web->get (server.url ("/coupe"), 1 << 20, error).has_value()); // jamais une moitié de fichier
    CHECK_FALSE (error.empty());
    CHECK_FALSE (web->get ("http://127.0.0.1:1/", 1 << 20, error).has_value());
    CHECK_FALSE (error.empty());

    // Serveur débordé : on réessaie, sans insister sans fin ; une adresse fausse n'est demandée qu'une fois.
    CHECK (web->get (server.url ("/reprend"), 1 << 20, error) == server.body);
    CHECK (server.count ("/reprend") == 3);
    CHECK_FALSE (web->get (server.url ("/deborde"), 1 << 20, error).has_value());
    CHECK (error.find ("503") != std::string::npos);
    CHECK (server.count ("/deborde") == 3);
    CHECK (server.count ("/absent") == 1);

    // L'application se ferme entre deux essais, ou pendant que le serveur se tait.
    {
        const auto other = createWebFetcher();
        std::jthread closer ([&other] { std::this_thread::sleep_for (std::chrono::milliseconds (1000)); other->cancel(); });
        const auto start = std::chrono::steady_clock::now();
        CHECK_FALSE (other->get (server.url ("/deborde"), 1 << 20, error).has_value());
        CHECK (std::chrono::steady_clock::now() - start < std::chrono::milliseconds (2000)); // sans annulation : 2,5 s
    }
    std::jthread closer ([&web] { std::this_thread::sleep_for (std::chrono::milliseconds (300)); web->cancel(); });
    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE (web->get (server.url ("/muet"), 1 << 20, error).has_value());
    CHECK (std::chrono::steady_clock::now() - start < std::chrono::seconds (5));
}

// Demande Internet : lancé à part, avec « --no-skip --test-case=*AutoEq* ».
TEST_CASE ("base AutoEq réelle : la liste, puis un profil de chaque sorte" * doctest::skip())
{
    const auto folder = juce::File::createTempFile ("console1202-autoeq");
    HeadphoneLibrary library (createWebFetcher(), folder.getChildFile ("INDEX.md").getFullPathName().toStdString());
    const auto wait = [] (auto&& done) { for (int i = 0; i < 3000 && ! done(); ++i) juce::Thread::sleep (10); };
    library.load();
    wait ([&] { return library.state() != HeadphoneLibrary::State::loading; });
    INFO (library.error());
    REQUIRE (library.state() == HeadphoneLibrary::State::ready);
    CHECK (library.size() > 5000);

    for (const char* query : { "Sennheiser HD 600", "DT 770 Pro 80", "Arctis Nova", "Arctis Nova 5" /* adresse avec « & » */, "64 Audio A12t m15", "Moondrop Blessing 2", "AirPods Pro" })
    {
        const auto found = library.search (query, 3);
        CAPTURE (std::string (query));
        REQUIRE_FALSE (found.empty());
        for (const auto& h : found)
        {
            CAPTURE (h.path);
            library.download (h);
            std::optional<HeadphoneLibrary::Result> result;
            wait ([&] { result = library.takeResult(); return result.has_value(); });
            REQUIRE (result.has_value());
            CAPTURE (result->message);
            REQUIRE (result->eq.has_value());
            CHECK (result->message.empty());
            CHECK (result->eq->numBands >= 5);
            CHECK (result->eq->preampDb <= 0.0f);
        }
    }
    folder.deleteRecursively();
}
