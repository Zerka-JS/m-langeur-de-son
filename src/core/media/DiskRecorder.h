// Enregistre sur disque ce que le thread audio lui donne, sans jamais le faire attendre : il dépose
// dans une file, un thread à part écrit le fichier.
#pragma once

#include "WavWriter.h"
#include "core/util/SpscQueue.h"

#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace c1202
{
class DiskRecorder
{
public:
    static constexpr int kSamplesPerPeak = 1024;

    // Crée le fichier aussitôt ; hasFailed() dit s'il n'a pas pu être créé.
    DiskRecorder (std::string path, double sampleRate, int numChannels);
    ~DiskRecorder() { finish(); }

    // --- Thread audio ---
    void push (const float* left, const float* right, int numSamples) noexcept;

    // --- Thread de messages ---
    void finish(); // écrit ce qui reste et ferme le fichier
    const std::string& path() const noexcept { return filePath; }
    double seconds() const noexcept { return (double) received.load (std::memory_order_relaxed) / rate; }
    bool hasFailed() const noexcept { return failed.load (std::memory_order_relaxed); }
    std::uint64_t droppedBlocks() const noexcept { return dropped.load (std::memory_order_relaxed); }
    std::vector<float> peaks (std::size_t from) const; // crêtes depuis la n-ième, pour dessiner la prise en cours

private:
    struct Frame { float left, right; };
    void run (std::stop_token);
    bool drain();

    const std::string filePath;
    const double rate;
    const int channelCount;
    WavWriter writer;
    SpscQueue<Frame> queue;
    std::vector<Frame> chunk;
    std::array<std::vector<float>, 2> planar;
    std::atomic<std::uint64_t> received { 0 }, dropped { 0 };
    std::atomic<bool> failed { false };

    mutable std::mutex peakMutex; // jamais pris par le thread audio
    std::vector<float> peakList;
    float runningPeak = 0.0f;
    int runningCount = 0;
    std::jthread thread;
};
} // namespace c1202
