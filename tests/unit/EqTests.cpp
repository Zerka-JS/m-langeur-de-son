// Correction du casque : lecture des profils, traitement, et bibliothèque AutoEq avec un faux réseau.
#include "AudioHelpers.h"
#include "control/HeadphoneLibrary.h"

#include <doctest/doctest.h>

#include <utility>

using namespace c1202;
using test::EngineHarness;
using test::waitUntil;

TEST_SUITE_BEGIN ("eq");

namespace
{
constexpr const char* kProfile = "Preamp: -6.3 dB\r\n"
                                 "Filter 1: ON LSC Fc 105 Hz Gain 6.5 dB Q 0.70\r\n"
                                 "Filter 2: ON PK Fc 2000 Hz Gain -3.2 dB Q 1.41\r\n"
                                 "Filter 3: ON HSC Fc 10000 Hz Gain -2.0 dB Q 0.70\r\n";

EqSettings profile()
{
    std::string message;
    return parseEqText (kProfile, message).value();
}

float sine (float hz, int i) { return 0.25f * std::sin ((float) (6.283185307179586 * hz * i / test::kRate)); }

// Gain d'un égaliseur déjà installé, mesuré avec une sinusoïde.
float measuredDb (const EqSettings& eq, float hz)
{
    ParametricEq dsp;
    dsp.prepare (test::kRate);
    double in = 0.0, out = 0.0;
    std::vector<float> l (480), r (480);
    for (int b = 0; b < 100; ++b)
    {
        for (int i = 0; i < 480; ++i)
            l[(size_t) i] = r[(size_t) i] = sine (hz, b * 480 + i);
        dsp.process (eq, l.data(), r.data(), 480);
        if (b >= 50)
            for (int i = 0; i < 480; ++i)
            {
                in += std::pow (sine (hz, b * 480 + i), 2.0);
                out += l[(size_t) i] * r[(size_t) i];
            }
    }
    return (float) (10.0 * std::log10 (out / in));
}

std::string refusal (const char* text)
{
    std::string message;
    CHECK_FALSE (parseEqText (text, message).has_value());
    return message;
}
} // namespace

TEST_CASE ("profil AutoEq : lu, et le son suit la courbe affichée")
{
    const auto eq = profile();
    CHECK (eq.on);
    CHECK (eq.preampDb == -6.3f);
    REQUIRE (eq.numBands == 3);
    CHECK (eq.bands[0] == EqBand { EqBand::Type::lowShelf, 105.0f, 6.5f, 0.70f });
    CHECK (eq.bands[1] == EqBand { EqBand::Type::peak, 2000.0f, -3.2f, 1.41f });
    CHECK (eq.bands[2].type == EqBand::Type::highShelf);

    CHECK (eq.responseDb (20.0f) == doctest::Approx (0.2f).epsilon (0.5));
    CHECK (eq.responseDb (2000.0f) == doctest::Approx (-9.5f).epsilon (0.02));
    for (const float hz : { 40.0f, 105.0f, 500.0f, 2000.0f, 5000.0f, 15000.0f })
    {
        CAPTURE (hz);
        CHECK (measuredDb (eq, hz) == doctest::Approx (eq.responseDb (hz)).epsilon (0.02));
    }
    // Les types que les profils emploient moins, sur un filtre chacun.
    const auto single = [] (EqBand::Type type, float hz) { EqSettings s; s.addBand ({ type, 1000.0f, 0.0f, 0.707f }); return s.responseDb (hz); };
    CHECK (single (EqBand::Type::lowPass, 1000.0f) == doctest::Approx (-3.0f).epsilon (0.02));
    CHECK (single (EqBand::Type::lowPass, 8000.0f) < -30.0f);
    CHECK (single (EqBand::Type::highPass, 125.0f) < -30.0f);
    CHECK (single (EqBand::Type::notch, 1000.0f) < -60.0f);
    CHECK (std::abs (single (EqBand::Type::notch, 20.0f)) < 0.1f);
}

TEST_CASE ("autres écritures : REW, Equalizer APO, virgules, filtres coupés")
{
    std::string message;
    const auto rew = parseEqText ("Filter Settings file\n\nEqualiser: Generic\n"
                                  "Filter  1: ON  PK       Fc    62,5 Hz  Gain  -4,0 dB  Q  2,00\n"
                                  "Filter  2: OFF PK       Fc     200 Hz  Gain  -9.0 dB  Q  1.00\n"
                                  "Filter  3: ON  None\n"
                                  "Filter: ON PK Fc 1,250 Hz Gain +3 dB BW Oct 1\n"
                                  "Filter  4: ON  HPQ      Fc 20 Hz\n", message);
    REQUIRE (rew.has_value());
    CHECK (message.empty());
    REQUIRE (rew->numBands == 3);
    CHECK (rew->bands[0] == EqBand { EqBand::Type::peak, 62.5f, -4.0f, 2.0f });
    CHECK (rew->bands[1].hz == 1250.0f);
    CHECK (rew->bands[1].q == doctest::Approx (1.414f).epsilon (0.01)); // une octave
    CHECK (rew->bands[2].type == EqBand::Type::highPass);

    // Sans préampli, il est calculé : la correction ne monte jamais le niveau, même sur une cloche étroite.
    CHECK (rew->preampDb < -2.9f);
    const auto narrow = parseEqText ("Filter 1: ON PK Fc 3333 Hz Gain 9 dB Q 40", message);
    CHECK (narrow->preampDb == doctest::Approx (-9.0f).epsilon (0.01));
    CHECK (parseEqText ("Filter 1: ON PK Fc 3333 Hz Gain -9 dB Q 4", message)->preampDb == doctest::Approx (0.0f));

    CHECK (parseEqText ("Preamp: -2 dB\nPreamp: -1 dB\nFilter: ON PK Fc 100 Hz Gain 1 dB Q 1\nFilter: ON IIR Order 2\n", message)->preampDb == -3.0f);
    CHECK (message.find ("1 filtre") != std::string::npos);
}

TEST_CASE ("correction illisible : refusée, en disant pourquoi")
{
    CHECK (refusal ("").find ("Aucun filtre") != std::string::npos);
    CHECK (refusal ("Filter 1: ON PK Fc Hz Gain dB Q").find ("Aucun filtre") != std::string::npos);
    CHECK (refusal ("GraphicEQ: 20 -1.0; 21 -1.1").find ("GraphicEQ") != std::string::npos);
    CHECK (refusal ("Channel: L\nFilter 1: ON PK Fc 100 Hz Gain 1 dB Q 1").find ("gauche") != std::string::npos);
    std::string many;
    for (int i = 0; i <= EqSettings::kMaxBands; ++i)
        many += "Filter: ON PK Fc 100 Hz Gain 1 dB Q 1\n";
    CHECK (refusal (many.c_str()).find ("Trop") != std::string::npos);
}

TEST_CASE ("allumer, éteindre ou changer de profil : ni clic, ni trace une fois éteint")
{
    ParametricEq dsp;
    dsp.prepare (test::kRate);
    auto on = profile(), off = on, other = on;
    off.on = false;
    other.bands[1].gainDb = 8.0f;
    std::vector<float> out, dry;
    int i = 0;
    const auto run = [&] (const EqSettings& eq, int blocks)
    {
        for (int b = 0; b < blocks; ++b)
        {
            std::vector<float> l (64), r (64);
            for (size_t n = 0; n < l.size(); ++n, ++i)
                l[n] = r[n] = sine (300.0f, i);
            dry.insert (dry.end(), l.begin(), l.end());
            dsp.process (eq, l.data(), r.data(), 64);
            out.insert (out.end(), l.begin(), l.end());
        }
    };
    run (off, 20);
    CHECK (out == dry); // au bit près
    for (const auto& eq : { on, other, off, on, off })
        run (eq, 7); // des changements plus rapides que le fondu
    run (off, 40);
    CHECK (test::roughness (out) < 1.5f * test::roughness (dry));
    CHECK (std::equal (out.end() - 256, out.end(), dry.end() - 256));
}

TEST_CASE ("dans la console : la bonne sortie, après l'enregistrement, sans latence")
{
    struct Recorder final : IConsoleGuest
    {
        void prepare (double, int) override {}
        void beginBlock (int) noexcept override {}
        bool render (const GuestMix&) noexcept override { return false; }
        void captureBuses (const BusBlock& b, int) noexcept override { heard = b.channels[A2][0][b.numSamples - 1]; }
        float heard = 0.0f;
    } recorder;
    EngineHarness h (&recorder);
    for (auto& s : h.strips)
        s.routes[A2] = true;
    auto state = ConsoleState::makeDefault();
    h.engine.setState (state);
    ConsoleEngine::OutputEqs eqs {};
    eqs[A2] = profile(); // -6,3 dB, et +6,5 dB dans le grave : le continu y passe presque inchangé
    eqs[A2].numBands = 0;
    eqs[A2].addBand ({ EqBand::Type::peak, 2000.0f, -3.2f, 1.41f });
    h.engine.setOutputEqs (eqs);
    h.setInput (0, 0.5f, 0.5f);
    h.settle();
    const float dry = h.last (A1), wet = h.last (A2);
    CHECK (dry > 0.1f);
    CHECK (wet == doctest::Approx (dry * std::pow (10.0f, -6.3f / 20.0f)).epsilon (0.01));
    CHECK (recorder.heard == doctest::Approx (dry).epsilon (0.001));
    CHECK (h.engine.latency().total() == 0);
    h.setInput (0, 0.0f, 0.0f);
    h.settle();
    CHECK (test::nonZeroPositions (h.impulse ({ 0 }, A2), 0.01f).front() == 0);
}

// --- Bibliothèque ---------------------------------------------------------------------------
namespace
{
constexpr const char* kIndex = "# Index\nThis is a list of all equalization profiles.\n\n"
                               "- [Denon AH-D600](./Innerfidelity/over-ear/Denon%20AH-D600) by Innerfidelity\n"
                               "- [Sennheiser HD 600](./Super%20Review/over-ear/Sennheiser%20HD%20600) by Super Review\n"
                               "- [Sennheiser HD 600](./oratory1990/over-ear/Sennheiser%20HD%20600) by oratory1990\n"
                               "- [Sennheiser HD 600](./Rtings/Bruel%20&%20Kjaer%205128%20over-ear/Sennheiser%20HD%20600) by Rtings on Bruel & Kjaer 5128\n"
                               "- [Sennheiser HD 6XX](./oratory1990/over-ear/Sennheiser%20HD%206XX) by oratory1990\n"
                               "- [64 Audio A12t (m15 Apex module)](./oratory1990/in-ear/64%20Audio%20A12t%20(m15%20Apex%20module)) by oratory1990\n"
                               "- [Piège](./../../ailleurs) by quelqu'un\n"
                               "- pas une ligne\n";

struct Web final : IWebFetcher
{
    struct Shared
    {
        std::mutex mutex;
        std::map<std::string, std::string> pages;
        std::vector<std::string> asked;
        std::string held; // adresse dont la réponse tarde ; « * » : toutes
        bool online = true, cancelled = false;
        std::size_t count() { const std::scoped_lock lock (mutex); return asked.size(); }
    };
    explicit Web (std::shared_ptr<Shared> s) : shared (std::move (s)) {}
    std::optional<std::string> get (const std::string& url, std::size_t, std::string& error) override
    {
        { const std::scoped_lock lock (shared->mutex); shared->asked.push_back (url); }
        waitUntil ([&] { const std::scoped_lock lock (shared->mutex); return (shared->held != url && shared->held != "*") || shared->cancelled; }, std::chrono::seconds (30));
        const std::scoped_lock lock (shared->mutex);
        const auto it = shared->pages.find (url);
        if (shared->online && ! shared->cancelled && it != shared->pages.end())
            return it->second;
        error = "Pas de réponse.";
        return std::nullopt;
    }
    void cancel() override { const std::scoped_lock lock (shared->mutex); shared->cancelled = true; }
    std::shared_ptr<Shared> shared;
};

struct LibrarySetup
{
    test::TemporaryFolder folder;
    std::string cache = fromPath (folder.path / "été" / "INDEX.md");
    std::shared_ptr<Web::Shared> web = std::make_shared<Web::Shared>();
    std::unique_ptr<HeadphoneLibrary> library;
    const std::string indexUrl = std::string (HeadphoneLibrary::kBaseUrl) + "INDEX.md";

    LibrarySetup()
    {
        web->pages[indexUrl] = kIndex;
        reopen();
    }
    void reopen() { library = std::make_unique<HeadphoneLibrary> (std::make_unique<Web> (web), cache); web->cancelled = false; }
    bool load (HeadphoneLibrary::State wanted = HeadphoneLibrary::State::ready)
    {
        library->load();
        return waitUntil ([&] { return library->state() == wanted; });
    }
    std::vector<std::string> names (const char* query)
    {
        std::vector<std::string> n;
        for (const auto& h : library->search (query))
            n.push_back (h.title());
        return n;
    }
};
using Names = std::vector<std::string>;
} // namespace

TEST_CASE ("liste AutoEq : noms, sources, bancs de mesure et adresses")
{
    const auto list = HeadphoneLibrary::parseIndex (kIndex);
    REQUIRE (list.size() == 6); // le piège et le texte sont écartés
    CHECK (list[3].name == "Sennheiser HD 600");
    CHECK (list[3].source == "Rtings");
    CHECK (list[3].rig == "Bruel & Kjaer 5128");
    CHECK_FALSE (list[3].isInEar());
    CHECK (HeadphoneLibrary::profileUrl (list[3]) == std::string (HeadphoneLibrary::kBaseUrl) + "Rtings/Bruel%20%26%20Kjaer%205128%20over-ear/Sennheiser%20HD%20600/Sennheiser%20HD%20600%20ParametricEQ.txt");
    CHECK (list[5].name == "64 Audio A12t (m15 Apex module)");
    CHECK (list[5].isInEar());
    CHECK (HeadphoneLibrary::profileUrl (list[5]).ends_with ("/64%20Audio%20A12t%20%28m15%20Apex%20module%29%20ParametricEQ.txt"));
}

TEST_CASE_FIXTURE (LibrarySetup, "recherche : le bon casque d'abord, la meilleure mesure en tête")
{
    CHECK (names ("hd 600").empty()); // pas encore chargée
    REQUIRE (load());
    const Names hd600 { "Sennheiser HD 600 (oratory1990)", "Sennheiser HD 600 (Rtings)", "Sennheiser HD 600 (Super Review)" };
    for (const char* query : { "hd 600", "HD600", "Sennheiser HD-600", "senn 600" })
    {
        CAPTURE (query);
        auto found = names (query);
        REQUIRE (found.size() >= 3);
        CHECK (Names (found.begin(), found.begin() + 3) == hd600);
    }
    CHECK (names ("600").back() == "Denon AH-D600 (Innerfidelity)"); // trouvé, mais en milieu de mot
    CHECK (names ("d600").front() == "Denon AH-D600 (Innerfidelity)");
    CHECK (names ("ath m50").empty());
    CHECK (names (" -- ").empty());
    CHECK (library->search ("sennheiser", 2).size() == 2);
}

TEST_CASE_FIXTURE (LibrarySetup, "liste gardée sur le disque : pas de réseau pendant une semaine, puis secours hors ligne")
{
    REQUIRE (load());
    CHECK (web->count() == 1);
    library->load(); // déjà là
    reopen();
    REQUIRE (load());
    CHECK (library->size() == 6);
    CHECK (web->count() == 1);

    // Trop vieille : redemandée. Sans réseau, elle sert encore.
    const auto old = std::filesystem::file_time_type::clock::now() - std::chrono::hours (24 * 30);
    std::filesystem::last_write_time (toPath (cache), old);
    web->online = false;
    reopen();
    REQUIRE (load());
    CHECK (web->count() == 2);
    CHECK (library->size() == 6);
}

TEST_CASE_FIXTURE (LibrarySetup, "sans réseau ni liste : un message, et on peut réessayer")
{
    web->online = false;
    REQUIRE (load (HeadphoneLibrary::State::failed));
    CHECK (library->error() == "Pas de réponse.");
    web->online = true;
    web->pages[indexUrl] = "<html>autre chose</html>";
    REQUIRE (load (HeadphoneLibrary::State::loading));
    REQUIRE (waitUntil ([&] { return library->state() == HeadphoneLibrary::State::failed; }));
    CHECK (library->error().find ("illisible") != std::string::npos);
    CHECK_FALSE (std::filesystem::exists (toPath (cache)));
    web->pages[indexUrl] = kIndex;
    CHECK (load());
}

TEST_CASE_FIXTURE (LibrarySetup, "profil : téléchargé, le dernier demandé l'emporte, un échec est expliqué")
{
    REQUIRE (load());
    const auto found = library->search ("hd 600");
    web->pages[HeadphoneLibrary::profileUrl (found[0])] = kProfile;
    web->pages[HeadphoneLibrary::profileUrl (found[1])] = "Filter 1: ON PK Fc 100 Hz Gain -1 dB Q 1";
    const auto wait = [&] { std::optional<HeadphoneLibrary::Result> r; waitUntil ([&] { r = library->takeResult(); return r.has_value(); }); return r; };

    library->download (found[0]);
    CHECK (library->isDownloading());
    auto r = wait();
    REQUIRE ((r && r->eq));
    CHECK (r->headphone == found[0]);
    CHECK (r->eq->numBands == 3);
    CHECK_FALSE (library->isDownloading());
    CHECK_FALSE (library->takeResult().has_value()); // une seule fois

    // Le premier arrive alors qu'un second est déjà demandé : il n'est pas rendu.
    const auto hold = [&] (const std::string& url) { const std::scoped_lock lock (web->mutex); web->held = url; };
    hold (HeadphoneLibrary::profileUrl (found[0]));
    const auto before = web->count();
    library->download (found[0]);
    REQUIRE (waitUntil ([&] { return web->count() == before + 1; }));
    library->download (found[1]);
    hold (HeadphoneLibrary::profileUrl (found[1]));
    REQUIRE (waitUntil ([&] { return web->count() == before + 2; }));
    CHECK (library->isDownloading());
    CHECK_FALSE (library->takeResult().has_value());
    hold ({});
    r = wait();
    REQUIRE ((r && r->eq));
    CHECK (r->headphone == found[1]);

    library->download (found[2]); // absent du serveur
    r = wait();
    REQUIRE (r.has_value());
    CHECK_FALSE (r->eq.has_value());
    CHECK (r->message == "Pas de réponse.");
}

TEST_CASE_FIXTURE (LibrarySetup, "quitter pendant un téléchargement n'attend pas le réseau")
{
    web->held = "*";
    library->load();
    REQUIRE (waitUntil ([&] { return web->count() == 1; }));
    const auto start = std::chrono::steady_clock::now();
    library.reset();
    CHECK (std::chrono::steady_clock::now() - start < std::chrono::seconds (2));
}

TEST_SUITE_END();
