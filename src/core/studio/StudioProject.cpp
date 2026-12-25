#include "StudioProject.h"

#include "core/media/WavWriter.h"
#include "core/util/FaderTaper.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>

namespace c1202
{
namespace
{
constexpr double kShortestClip = 0.005;

template <typename List> auto findId (List& list, std::uint64_t id)
{
    return std::find_if (list.begin(), list.end(), [id] (const auto& item) { return item.id == id; });
}

// Des fondus plus longs que le clip se partagent sa durée.
void fitFades (StudioClip& c)
{
    const double length = std::max (0.0, c.length);
    c.fadeIn  = std::clamp (c.fadeIn, 0.0, length);
    c.fadeOut = std::clamp (c.fadeOut, 0.0, length);
    if (const double sum = c.fadeIn + c.fadeOut; sum > length && sum > 0.0)
    {
        c.fadeIn *= length / sum;
        c.fadeOut = length - c.fadeIn;
    }
}
} // namespace

// --- Lecture --------------------------------------------------------------------------------
double StudioProject::end() const noexcept
{
    double last = 0.0;
    for (const auto& t : tracks)
        for (const auto& c : t.clips)
            last = std::max (last, c.end());
    return last;
}

const StudioTrack* StudioProject::track (std::uint64_t id) const
{
    const auto it = findId (tracks, id);
    return it == tracks.end() ? nullptr : &*it;
}
StudioTrack* StudioProject::track (std::uint64_t id) { return const_cast<StudioTrack*> (std::as_const (*this).track (id)); }

const StudioClip* StudioProject::clip (std::uint64_t id) const
{
    for (const auto& t : tracks)
        if (const auto it = findId (t.clips, id); it != t.clips.end())
            return &*it;
    return nullptr;
}
StudioClip* StudioProject::clip (std::uint64_t id) { return const_cast<StudioClip*> (std::as_const (*this).clip (id)); }

StudioTrack* StudioProject::trackOf (std::uint64_t clipId)
{
    for (auto& t : tracks)
        if (findId (t.clips, clipId) != t.clips.end())
            return &t;
    return nullptr;
}

// --- Édition --------------------------------------------------------------------------------
StudioTrack* StudioProject::addTrack (std::string trackName)
{
    std::array<bool, kMaxStudioTracks> used {};
    for (const auto& t : tracks)
        used[(size_t) t.slot] = true;
    const auto free = std::find (used.begin(), used.end(), false);
    if (free == used.end())
        return nullptr;
    StudioTrack t;
    t.id     = nextId++;
    t.slot   = (int) (free - used.begin());
    t.colour = (int) tracks.size();
    t.name   = std::move (trackName);
    tracks.push_back (std::move (t));
    return &tracks.back();
}

void StudioProject::removeTrack (std::uint64_t id) { std::erase_if (tracks, [id] (const auto& t) { return t.id == id; }); }

void StudioProject::moveTrack (std::uint64_t id, int position)
{
    const auto it = findId (tracks, id);
    if (it == tracks.end())
        return;
    auto moved = std::move (*it);
    tracks.erase (it);
    tracks.insert (tracks.begin() + std::clamp (position, 0, (int) tracks.size()), std::move (moved));
}

StudioClip* StudioProject::addClip (std::uint64_t trackId, StudioClip c)
{
    auto* t = track (trackId);
    if (t == nullptr)
        return nullptr;
    c.id    = nextId++;
    c.start = std::max (0.0, c.start);
    fitFades (c);
    t->clips.push_back (std::move (c));
    return &t->clips.back();
}

void StudioProject::removeClip (std::uint64_t id)
{
    for (auto& t : tracks)
        std::erase_if (t.clips, [id] (const auto& c) { return c.id == id; });
}

void StudioProject::moveClip (std::uint64_t id, double start, std::uint64_t toTrack)
{
    auto* from = trackOf (id);
    auto* to   = track (toTrack);
    if (from == nullptr || to == nullptr)
        return;
    auto moved = *clip (id);
    std::erase_if (from->clips, [id] (const auto& c) { return c.id == id; });
    moved.start = std::max (0.0, start);
    to->clips.push_back (std::move (moved)); // en dernier : dessiné par-dessus les autres
}

std::uint64_t StudioProject::splitClip (std::uint64_t id, double time)
{
    auto* owner = trackOf (id);
    if (owner == nullptr)
        return 0;
    auto& left = *clip (id);
    if (time < left.start + kShortestClip || time > left.end() - kShortestClip)
        return 0;
    auto right = left;
    right.id     = nextId++;
    right.start  = time;
    right.offset = left.offset + time - left.start;
    right.length = left.end() - time;
    right.fadeIn = 0.0;
    left.length  = time - left.start;
    left.fadeOut = 0.0;
    fitFades (left);
    fitFades (right);
    const auto newId = right.id;
    owner->clips.push_back (std::move (right));
    return newId;
}

void StudioProject::trimStart (std::uint64_t id, double start)
{
    if (auto* c = clip (id))
    {
        const double end = c->end();
        // Ni avant le début du fichier, ni avant celui de la ligne de temps.
        const double at = std::max (std::max (0.0, c->start - c->offset), std::min (start, end - kShortestClip));
        c->offset += at - c->start;
        c->start  = at;
        c->length = end - at;
        fitFades (*c);
    }
}

void StudioProject::trimEnd (std::uint64_t id, double end, double fileLength)
{
    if (auto* c = clip (id))
    {
        c->length = std::clamp (end - c->start, kShortestClip, std::max (kShortestClip, fileLength - c->offset));
        fitFades (*c);
    }
}

void StudioProject::eraseRange (std::uint64_t trackId, double from, double to)
{
    auto* t = track (trackId);
    if (t == nullptr || to <= from)
        return;
    std::vector<std::uint64_t> ids;
    for (const auto& c : t->clips)
        if (c.start < to && c.end() > from)
            ids.push_back (c.id);
    for (auto id : ids)
    {
        if (clip (id)->start < from - kShortestClip)
        {
            const auto right = splitClip (id, from);
            if (right == 0)
                continue; // ne dépasse que d'un cheveu
            id = right;
        }
        if (clip (id)->end() > to + kShortestClip)
            splitClip (id, to); // la suite devient un clip à part, conservé
        removeClip (id);
    }
}

bool StudioProject::crossfade (std::uint64_t a, std::uint64_t b)
{
    auto *left = clip (a), *right = clip (b);
    if (left == nullptr || right == nullptr || trackOf (a) != trackOf (b))
        return false;
    if (left->start > right->start)
        std::swap (left, right);
    const double overlap = left->end() - right->start;
    if (overlap <= 0.0 || right->end() <= left->end())
        return false;
    left->fadeOut = right->fadeIn = overlap;
    fitFades (*left);
    fitFades (*right);
    return true;
}

void StudioProject::sanitise()
{
    const auto clean = [] (auto value, auto low, auto high, auto fallback) { return std::isfinite (value) ? std::clamp (value, low, high) : fallback; };
    constexpr double kLongest = 86400.0;
    bpm         = clean (bpm, 30.0, 300.0, 120.0);
    beatsPerBar = std::clamp (beatsPerBar, 1, 12);
    loopStart   = clean (loopStart, 0.0, kLongest, 0.0);
    loopEnd     = clean (loopEnd, 0.0, kLongest, 8.0);
    if (loopEnd < loopStart)
        std::swap (loopStart, loopEnd);

    if (tracks.size() > (size_t) kMaxStudioTracks)
        tracks.resize ((size_t) kMaxStudioTracks);
    std::array<bool, kMaxStudioTracks> used {};
    for (auto& t : tracks)
    {
        if (t.slot < 0 || t.slot >= kMaxStudioTracks || used[(size_t) t.slot])
            t.slot = (int) (std::find (used.begin(), used.end(), false) - used.begin());
        used[(size_t) t.slot] = true;
        t.volumeDb = clean (t.volumeDb, kFaderMinDb, kFaderMaxDb, 0.0f);
        t.pan      = clean (t.pan, -1.0f, 1.0f, 0.0f);
        for (auto* eq : { &t.highDb, &t.midDb, &t.lowDb })
            *eq = clean (*eq, -spec::kEqRangeDb, spec::kEqRangeDb, 0.0f);
        t.output = t.output >= 0 && t.output < kNumDestinations ? t.output : kUsbDestination;
        const int inputs = t.input.kind == RecordSource::Kind::bus ? kNumBuses : spec::kNumChannels;
        if (t.input.index < 0 || t.input.index >= inputs)
            t.input = {};
        t.colour = std::max (0, t.colour);
        std::erase_if (t.clips, [] (const StudioClip& c) { return c.path.empty() || ! std::isfinite (c.start) || ! std::isfinite (c.length) || ! std::isfinite (c.offset) || c.length <= 0.0; });
        for (auto& c : t.clips)
        {
            c.start  = std::clamp (c.start, 0.0, kLongest);
            c.offset = std::clamp (c.offset, 0.0, kLongest);
            c.length = std::min (c.length, kLongest);
            c.gainDb = clean (c.gainDb, -60.0f, 24.0f, 0.0f);
            c.fadeIn  = clean (c.fadeIn, 0.0, kLongest, 0.0);
            c.fadeOut = clean (c.fadeOut, 0.0, kLongest, 0.0);
            fitFades (c);
        }
        std::erase_if (t.volumeCurve, [] (const AutomationPoint& p) { return ! std::isfinite (p.time) || ! std::isfinite (p.db) || p.time < 0.0; });
        for (auto& p : t.volumeCurve)
            p.db = std::clamp (p.db, kFaderMinDb, kFaderMaxDb);
        std::stable_sort (t.volumeCurve.begin(), t.volumeCurve.end(), [] (const auto& a, const auto& b) { return a.time < b.time; });
    }
}

float automationAt (const std::vector<AutomationPoint>& curve, double time) noexcept
{
    if (curve.empty())
        return 0.0f;
    const auto next = std::upper_bound (curve.begin(), curve.end(), time, [] (double t, const AutomationPoint& p) { return t < p.time; });
    if (next == curve.begin())
        return curve.front().db;
    if (next == curve.end())
        return curve.back().db;
    const auto& a = *(next - 1);
    const double span = next->time - a.time;
    return span <= 0.0 ? next->db : a.db + (next->db - a.db) * (float) ((time - a.time) / span);
}

// --- Fichier --------------------------------------------------------------------------------
namespace studio
{
namespace
{
using Json = nlohmann::ordered_json;

constexpr std::array<const char*, 4> kSourceNames { "none", "input", "channel", "bus" };

std::string relativeTo (const std::string& path, const std::string& folder)
{
    if (folder.empty())
        return path;
    const auto relative = toPath (path).lexically_relative (toPath (folder));
    if (relative.empty() || *relative.begin() == "..")
        return path;
    const auto text = relative.generic_u8string(); // toujours « / », même écrit sous Windows
    return { text.begin(), text.end() };
}

std::string absoluteFrom (const std::string& path, const std::string& folder)
{
    const auto p = toPath (path);
    return folder.empty() || p.is_absolute() ? path : fromPath ((toPath (folder) / p).lexically_normal());
}

template <typename T> void read (const Json& j, const char* key, T& out)
{
    const auto it = j.find (key);
    if (it == j.end())
        return;
    if constexpr (std::is_same_v<T, bool>)
    {
        if (it->is_boolean()) out = it->template get<bool>();
    }
    else if constexpr (std::is_same_v<T, std::string>)
    {
        if (it->is_string()) out = it->template get<std::string>();
    }
    else if constexpr (std::is_integral_v<T>)
    {
        if (it->is_number_integer()) out = (T) std::clamp<std::int64_t> (it->template get<std::int64_t>(), -1000000, 1000000);
    }
    else if (it->is_number())
        out = it->template get<T>();
}
} // namespace

std::string toJson (const StudioProject& p, const std::string& folder)
{
    Json root;
    root["format"]      = kFormatName;
    root["version"]     = kFormatVersion;
    root["name"]        = p.name;
    root["bpm"]         = p.bpm;
    root["beatsPerBar"] = p.beatsPerBar;
    root["metronome"]   = p.metronome;
    root["countIn"]     = p.countIn;
    root["loop"]        = { { "on", p.looping }, { "start", p.loopStart }, { "end", p.loopEnd } };
    auto tracks = Json::array();
    for (const auto& t : p.tracks)
    {
        auto clips = Json::array();
        for (const auto& c : t.clips)
            clips.push_back ({ { "file", relativeTo (c.path, folder) }, { "name", c.name }, { "start", c.start }, { "offset", c.offset }, { "length", c.length },
                               { "gainDb", c.gainDb }, { "fadeIn", c.fadeIn }, { "fadeOut", c.fadeOut }, { "mute", c.mute } });
        auto curve = Json::array();
        for (const auto& a : t.volumeCurve)
            curve.push_back ({ a.time, a.db });
        tracks.push_back ({ { "name", t.name }, { "colour", t.colour }, { "volumeDb", t.volumeDb }, { "pan", t.pan },
                            { "eq", { { "highDb", t.highDb }, { "midDb", t.midDb }, { "lowDb", t.lowDb } } },
                            { "mute", t.mute }, { "solo", t.solo }, { "armed", t.armed },
                            { "input", { { "kind", kSourceNames[(size_t) t.input.kind] }, { "index", t.input.index + 1 } } },
                            { "output", t.output == kUsbDestination ? Json ("USB") : Json (t.output + 1) },
                            { "automation", { { "on", t.automationOn }, { "shown", t.automationShown }, { "volume", std::move (curve) } } },
                            { "clips", std::move (clips) } });
    }
    root["tracks"] = std::move (tracks);
    return root.dump (2, ' ', false, Json::error_handler_t::replace);
}

LoadResult fromJson (std::string_view text, const std::string& folder)
{
    const auto root = Json::parse (text, nullptr, false);
    std::string format;
    if (root.is_object())
        read (root, "format", format);
    if (format != kFormatName)
        return { {}, "Le fichier n'est pas un projet du studio Console 1202." };
    int version = 0;
    read (root, "version", version);
    if (version > kFormatVersion)
        return { {}, "Ce projet vient d'une version plus récente de l'application." };

    StudioProject p;
    read (root, "name", p.name);
    read (root, "bpm", p.bpm);
    read (root, "beatsPerBar", p.beatsPerBar);
    read (root, "metronome", p.metronome);
    read (root, "countIn", p.countIn);
    if (const auto l = root.find ("loop"); l != root.end() && l->is_object())
    {
        read (*l, "on", p.looping);
        read (*l, "start", p.loopStart);
        read (*l, "end", p.loopEnd);
    }
    if (const auto tracks = root.find ("tracks"); tracks != root.end() && tracks->is_array())
        for (const auto& j : *tracks)
        {
            auto* t = j.is_object() ? p.addTrack ("Piste") : nullptr;
            if (t == nullptr)
                continue;
            const auto id = t->id;
            read (j, "name", t->name);
            read (j, "colour", t->colour);
            read (j, "volumeDb", t->volumeDb);
            read (j, "pan", t->pan);
            read (j, "mute", t->mute);
            read (j, "solo", t->solo);
            read (j, "armed", t->armed);
            if (const auto eq = j.find ("eq"); eq != j.end() && eq->is_object())
            {
                read (*eq, "highDb", t->highDb);
                read (*eq, "midDb", t->midDb);
                read (*eq, "lowDb", t->lowDb);
            }
            if (const auto in = j.find ("input"); in != j.end() && in->is_object())
            {
                std::string kind;
                int index = 1;
                read (*in, "kind", kind);
                read (*in, "index", index);
                for (size_t k = 0; k < kSourceNames.size(); ++k)
                    if (kind == kSourceNames[k])
                        t->input = { (RecordSource::Kind) k, index - 1 };
            }
            if (const auto out = j.find ("output"); out != j.end() && out->is_number_integer())
            {
                int output = 0;
                read (j, "output", output);
                t->output = output - 1;
            }
            if (const auto a = j.find ("automation"); a != j.end() && a->is_object())
            {
                read (*a, "on", t->automationOn);
                read (*a, "shown", t->automationShown);
                if (const auto curve = a->find ("volume"); curve != a->end() && curve->is_array())
                    for (const auto& point : *curve)
                        if (point.is_array() && point.size() == 2 && point[0].is_number() && point[1].is_number())
                            t->volumeCurve.push_back ({ point[0].get<double>(), point[1].get<float>() });
            }
            if (const auto clips = j.find ("clips"); clips != j.end() && clips->is_array())
                for (const auto& k : *clips)
                {
                    if (! k.is_object())
                        continue;
                    StudioClip c;
                    read (k, "file", c.path);
                    read (k, "name", c.name);
                    read (k, "start", c.start);
                    read (k, "offset", c.offset);
                    read (k, "length", c.length);
                    read (k, "gainDb", c.gainDb);
                    read (k, "fadeIn", c.fadeIn);
                    read (k, "fadeOut", c.fadeOut);
                    read (k, "mute", c.mute);
                    c.path = absoluteFrom (c.path, folder);
                    p.addClip (id, std::move (c));
                }
        }
    p.sanitise();
    return { std::move (p), {} };
}
} // namespace studio
} // namespace c1202
