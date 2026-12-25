#include "MediaPool.h"

#include <algorithm>
#include <utility>

namespace c1202
{
MediaPool::MediaPool (AudioDecoder d) : decode (std::move (d))
{
    for (int i = 0; i < 2; ++i)
        workers.emplace_back ([this] (std::stop_token token) { run (token); });
}

MediaPool::~MediaPool()
{
    cancelled.store (true);
    for (auto& w : workers)
        w.request_stop();
    workers.clear(); // attend la fin de chacun
}

std::shared_ptr<const Media> MediaPool::request (const std::string& path, bool urgent)
{
    const std::scoped_lock lock (mutex);
    auto& entry = known[path];
    // Un échec n'est pas retenu : le disque peut avoir été rebranché.
    if (auto existing = entry.lock(); existing != nullptr && ! existing->hasFailed())
    {
        if (const auto it = std::find (waiting.begin(), waiting.end(), existing); urgent && it != waiting.end())
        {
            waiting.erase (it);
            waiting.push_front (existing);
        }
        return existing;
    }
    auto media  = std::make_shared<Media>();
    media->path = path;
    entry       = media;
    urgent ? waiting.push_front (media) : waiting.push_back (media);
    wake.notify_one();
    return media;
}

void MediaPool::run (std::stop_token token)
{
    while (true)
    {
        std::shared_ptr<Media> media;
        {
            std::unique_lock lock (mutex);
            if (! wake.wait (lock, token, [this] { return ! waiting.empty(); }))
                return;
            media = std::move (waiting.front());
            waiting.pop_front();
        }
        if (media.use_count() == 1) // plus personne ne l'attend
            continue;
        media->audio = decode (media->path, media->error, media->progress, cancelled);
        if (media->audio != nullptr)
            media->analysis = analyseAudio (*media->audio, &cancelled);
        media->state.store (media->audio != nullptr ? Media::State::ready : Media::State::failed, std::memory_order_release);
    }
}
} // namespace c1202
