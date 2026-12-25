#include "DiskRecorder.h"

#include <chrono>
#include <cmath>
#include <utility>

namespace c1202
{
namespace
{
constexpr std::size_t kChunk = 8192;
constexpr double kQueueSeconds = 6.0; // largement de quoi absorber un disque qui s'endort
} // namespace

DiskRecorder::DiskRecorder (std::string path, double sampleRate, int numChannels)
    : filePath (std::move (path)), rate (sampleRate), channelCount (numChannels), queue ((std::size_t) (sampleRate * kQueueSeconds)), chunk (kChunk)
{
    for (auto& p : planar)
        p.resize (kChunk);
    if (! writer.open (filePath, rate, channelCount))
        failed.store (true);
    thread = std::jthread ([this] (std::stop_token token) { run (token); });
}

void DiskRecorder::push (const float* left, const float* right, int numSamples) noexcept
{
    received.fetch_add ((std::uint64_t) numSamples, std::memory_order_relaxed);
    if (! queue.pushAll ((std::size_t) numSamples, [left, right] (std::size_t i) { return Frame { left[i], right[i] }; }))
        dropped.fetch_add (1, std::memory_order_relaxed);
}

void DiskRecorder::finish()
{
    if (! thread.joinable())
        return;
    thread.request_stop();
    thread.join();
}

bool DiskRecorder::drain()
{
    const auto count = queue.popSome (chunk.data(), chunk.size());
    if (count == 0)
        return false;
    {
        const std::scoped_lock lock (peakMutex);
        for (std::size_t i = 0; i < count; ++i)
        {
            planar[0][i] = chunk[i].left;
            planar[1][i] = chunk[i].right;
            runningPeak  = std::max ({ runningPeak, std::abs (chunk[i].left), std::abs (chunk[i].right) });
            if (++runningCount == kSamplesPerPeak)
            {
                peakList.push_back (runningPeak);
                runningPeak  = 0.0f;
                runningCount = 0;
            }
        }
    }
    const std::array<const float*, 2> channels { planar[0].data(), planar[1].data() };
    if (! failed.load() && ! writer.write (channels.data(), count))
        failed.store (true); // disque plein ou débranché
    return true;
}

void DiskRecorder::run (std::stop_token token)
{
    using Clock = std::chrono::steady_clock;
    auto lastHeader = Clock::now();
    while (! token.stop_requested())
    {
        while (drain()) {}
        if (Clock::now() - lastHeader > std::chrono::seconds (1))
        {
            writer.updateHeader();
            lastHeader = Clock::now();
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
    }
    while (drain()) {}
    writer.close();
}

std::vector<float> DiskRecorder::peaks (std::size_t from) const
{
    const std::scoped_lock lock (peakMutex);
    return from >= peakList.size() ? std::vector<float>() : std::vector<float> (peakList.begin() + (std::ptrdiff_t) from, peakList.end());
}
} // namespace c1202
