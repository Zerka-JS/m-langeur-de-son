#include "StudioExport.h"

#include <utility>

namespace c1202
{
StudioExport::StudioExport (std::unique_ptr<StudioPlan> plan, std::string p, double sampleRate, double from, double to)
    : filePath (std::move (p)), rate (sampleRate), start (from), end (to)
{
    thread = std::jthread ([this, held = std::move (plan)] (std::stop_token token) mutable { run (token, std::move (held)); });
}

void StudioExport::run (std::stop_token token, std::unique_ptr<StudioPlan> plan)
{
    constexpr int kBlock = 1024;
    plan->looping = plan->metronome = false;
    const auto engine = std::make_unique<StudioEngine>(); // le même moteur qu'en lecture : le fichier est ce qu'on entend
    engine->publish (std::move (plan));
    engine->prepare (rate, kBlock);
    engine->seek (start);
    engine->play();

    WavWriter writer;
    success = writer.open (filePath, rate, 2);
    std::array<std::vector<float>, 2> buffer { std::vector<float> (kBlock), std::vector<float> (kBlock) };
    GuestMix mix;
    mix.numSamples = kBlock;
    mix.sampleRate = rate;
    for (auto& t : mix.targets)
        t = { { buffer[0].data(), buffer[1].data() }, false };

    const auto total = (std::int64_t) std::llround ((end - start) * rate);
    for (std::int64_t at = 0; at < total && success && ! token.stop_requested(); at += kBlock)
    {
        for (auto& side : buffer)
            std::fill (side.begin(), side.end(), 0.0f);
        engine->beginBlock (kBlock);
        engine->render (mix);
        const auto count = (std::size_t) std::min<std::int64_t> (kBlock, total - at);
        for (const auto& side : buffer)
            for (std::size_t i = 0; i < count; ++i)
                highest = std::max (highest, std::abs (side[i]));
        const std::array<const float*, 2> channels { buffer[0].data(), buffer[1].data() };
        success = writer.write (channels.data(), count);
        done.store ((float) ((double) (at + (std::int64_t) count) / (double) total), std::memory_order_relaxed);
    }
    writer.close();
    if (token.stop_requested())
        success = false;
    if (! success)
    {
        std::error_code ignored;
        std::filesystem::remove (toPath (filePath), ignored); // jamais de fichier tronqué
    }
    finished.store (true, std::memory_order_release);
}
} // namespace c1202
