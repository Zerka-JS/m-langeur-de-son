#include "HeadphoneLibrary.h"

#include "core/media/WavWriter.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iterator>
#include <tuple>
#include <utility>

namespace c1202
{
namespace
{
constexpr std::size_t kMaxIndexBytes = 16 << 20, kMaxProfileBytes = 256 << 10;
constexpr auto kCacheLife = std::chrono::hours (7 * 24);
// De la mesure la plus fiable à la moins fiable ; les autres sources viennent ensuite.
constexpr std::array<std::string_view, 5> kBestSources { "oratory1990", "crinacle", "Rtings", "Innerfidelity", "Super Review" };

// Mots en minuscules, sans ponctuation : « DT-770 Pro » donne « dt », « 770 », « pro ».
std::vector<std::string> wordsOf (std::string_view text)
{
    std::vector<std::string> words { {} };
    for (const char c : text)
    {
        const char low = c >= 'A' && c <= 'Z' ? (char) (c + 32) : c;
        if ((low >= 'a' && low <= 'z') || (low >= '0' && low <= '9'))
            words.back() += low;
        else if (! words.back().empty())
            words.emplace_back();
    }
    if (words.back().empty())
        words.pop_back();
    return words;
}

std::string percentDecode (std::string_view in)
{
    const auto digit = [] (char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i)
        if (in[i] == '%' && i + 2 < in.size() && digit (in[i + 1]) >= 0 && digit (in[i + 2]) >= 0)
        {
            out += (char) (digit (in[i + 1]) * 16 + digit (in[i + 2]));
            i += 2;
        }
        else
            out += in[i];
    return out;
}

std::string percentEncode (std::string_view in)
{
    constexpr const char* digits = "0123456789ABCDEF";
    std::string out;
    for (const char c : in)
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::string_view ("-_.~/").find (c) != std::string_view::npos)
            out += c;
        else
            ((out += '%') += digits[(unsigned char) c >> 4]) += digits[c & 15];
    return out;
}

std::string readFile (const std::filesystem::path& path)
{
    std::ifstream file (path, std::ios::binary);
    return { std::istreambuf_iterator<char> (file), {} };
}
} // namespace

// --- Base -----------------------------------------------------------------------------------
// Une ligne : « - [Nom](./source/banc/Nom) by source on banc ». Un nom ou un dossier peut contenir des parenthèses.
std::vector<Headphone> HeadphoneLibrary::parseIndex (std::string_view text)
{
    std::vector<Headphone> found;
    while (! text.empty())
    {
        const auto end = text.find_first_of ("\r\n");
        const auto line = text.substr (0, end);
        text.remove_prefix (end == std::string_view::npos ? text.size() : end + 1);

        const auto link = line.find ("](./"), by = line.rfind (") by ");
        if (! line.starts_with ("- [") || link == std::string_view::npos || by == std::string_view::npos || by < link + 4)
            continue;
        Headphone h;
        h.name = line.substr (3, link - 3);
        h.path = percentEncode (percentDecode (line.substr (link + 4, by - link - 4)));
        auto source = line.substr (by + 5);
        if (const auto on = source.find (" on "); on != std::string_view::npos)
        {
            h.rig  = source.substr (on + 4);
            source = source.substr (0, on);
        }
        h.source = source;
        if (! h.name.empty() && ! h.source.empty() && h.path.find ("..") == std::string::npos)
            found.push_back (std::move (h));
    }
    return found;
}

std::string HeadphoneLibrary::profileUrl (const Headphone& h)
{
    return kBaseUrl + h.path + "/" + h.path.substr (h.path.rfind ('/') + 1) + "%20ParametricEQ.txt";
}

std::vector<Headphone> HeadphoneLibrary::search (std::string_view query, std::size_t limit) const
{
    const auto wantedWords = wordsOf (query);
    if (wantedWords.empty())
        return {};
    std::string joined;
    for (const auto& w : wantedWords)
        joined += w;

    const std::scoped_lock lock (mutex);
    // Rang : ressemblance, longueur du nom, nom, source. Le plus petit gagne.
    std::vector<std::tuple<int, std::size_t, std::string_view, std::ptrdiff_t, const Headphone*>> found;
    for (const auto& h : headphones)
    {
        const auto words = wordsOf (h.name);
        std::string whole;
        std::vector<std::size_t> starts;
        for (const auto& w : words)
        {
            starts.push_back (whole.size());
            whole += w;
        }
        const auto every  = [&] (auto&& matches) { return std::all_of (wantedWords.begin(), wantedWords.end(), [&] (const std::string& w) { return std::any_of (words.begin(), words.end(), [&] (const std::string& in) { return matches (in, w); }); }); };
        const auto at     = whole.find (joined);
        const bool atWord = std::any_of (starts.begin(), starts.end(), [&] (std::size_t s) { return whole.compare (s, joined.size(), joined) == 0; });
        int rank = 0;
        if (words == wantedWords)
            rank = 0;
        else if (atWord) // « hd600 » trouve « HD 600 »
            rank = 1;
        else if (every ([] (const std::string& in, const std::string& w) { return in.starts_with (w); }))
            rank = 2;
        else if (at != std::string::npos || every ([] (const std::string& in, const std::string& w) { return in.find (w) != std::string::npos; }))
            rank = 3;
        else
            continue;
        found.emplace_back (rank, h.name.size(), h.name, std::find (kBestSources.begin(), kBestSources.end(), h.source) - kBestSources.begin(), &h);
    }
    const auto count = std::min (limit, found.size());
    std::partial_sort (found.begin(), found.begin() + (std::ptrdiff_t) count, found.end());
    std::vector<Headphone> best;
    for (std::size_t i = 0; i < count; ++i)
        best.push_back (*std::get<const Headphone*> (found[i]));
    return best;
}

// --- Thread de travail ----------------------------------------------------------------------
HeadphoneLibrary::HeadphoneLibrary (std::unique_ptr<IWebFetcher> w, std::string cacheFile)
    : web (std::move (w)), cache (std::move (cacheFile)), worker ([this] (std::stop_token token) { run (token); }) {}

HeadphoneLibrary::~HeadphoneLibrary()
{
    worker.request_stop();
    web->cancel();
    worker.join();
}

void HeadphoneLibrary::load()
{
    const std::scoped_lock lock (mutex);
    if (now == State::loading || now == State::ready)
        return;
    now = State::loading;
    wake.notify_one();
}

void HeadphoneLibrary::download (const Headphone& h)
{
    const std::scoped_lock lock (mutex);
    wanted      = h;
    downloading = true;
    result.reset();
    wake.notify_one();
}

HeadphoneLibrary::State HeadphoneLibrary::state() const { const std::scoped_lock lock (mutex); return now; }
std::string HeadphoneLibrary::error() const { const std::scoped_lock lock (mutex); return problem; }
std::size_t HeadphoneLibrary::size() const { const std::scoped_lock lock (mutex); return headphones.size(); }
bool HeadphoneLibrary::isDownloading() const { const std::scoped_lock lock (mutex); return downloading; }
std::optional<HeadphoneLibrary::Result> HeadphoneLibrary::takeResult() { const std::scoped_lock lock (mutex); return std::exchange (result, std::nullopt); }

void HeadphoneLibrary::run (std::stop_token token)
{
    while (true)
    {
        std::optional<Headphone> target;
        {
            std::unique_lock lock (mutex);
            if (! wake.wait (lock, token, [this] { return wanted.has_value() || now == State::loading; }))
                return;
            target = std::exchange (wanted, std::nullopt);
        }
        if (target)
        {
            Result r { *target, {}, {} };
            if (const auto text = web->get (profileUrl (*target), kMaxProfileBytes, r.message))
                r.eq = parseEqText (*text, r.message);
            const std::scoped_lock lock (mutex);
            if (wanted) // un autre a été choisi entre-temps
                continue;
            result      = std::move (r);
            downloading = false;
            continue;
        }
        std::string why;
        auto index = readIndex (why);
        const std::scoped_lock lock (mutex);
        now        = index.empty() ? State::failed : State::ready;
        problem    = std::move (why);
        headphones = std::move (index);
    }
}

std::vector<Headphone> HeadphoneLibrary::readIndex (std::string& error)
{
    const auto file = toPath (cache);
    std::error_code ignored;
    const auto written = std::filesystem::last_write_time (file, ignored);
    const bool fresh   = ! ignored && std::filesystem::file_time_type::clock::now() - written < kCacheLife;
    if (fresh)
        if (auto known = parseIndex (readFile (file)); ! known.empty())
            return known;

    if (const auto text = web->get (std::string (kBaseUrl) + "INDEX.md", kMaxIndexBytes, error))
    {
        if (auto found = parseIndex (*text); ! found.empty())
        {
            // Écrit à côté puis renommé : une coupure ne laisse pas une liste tronquée.
            std::filesystem::create_directories (file.parent_path(), ignored);
            const auto partial = toPath (cache + ".part");
            std::ofstream out (partial, std::ios::binary | std::ios::trunc);
            out.write (text->data(), (std::streamsize) text->size());
            out.close();
            if (out)
                std::filesystem::rename (partial, file, ignored);
            return found;
        }
        error = "La liste reçue est illisible.";
    }
    return parseIndex (readFile (file)); // hors ligne : l'ancienne liste vaut mieux que rien
}
} // namespace c1202
