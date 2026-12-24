// Mixage du projet dans un fichier WAV, plus vite que le temps réel et sans toucher à ce qui joue. C'est
// le mixage du studio seul : pour y mettre les effets de la console, on enregistre L MIX R sur une piste.
#pragma once

#include "StudioEngine.h"

#include <string>
#include <thread>

namespace c1202
{
class StudioExport
{
public:
    StudioExport (std::unique_ptr<StudioPlan>, std::string path, double sampleRate, double from, double to);

    float progress() const noexcept { return done.load (std::memory_order_relaxed); }
    bool isFinished() const noexcept { return finished.load (std::memory_order_acquire); }
    void cancel() { thread.request_stop(); }

    // Une fois terminé.
    bool succeeded() const noexcept { return success; }
    float peak() const noexcept { return highest; } // au-delà de 1, le fichier écrête
    const std::string& path() const noexcept { return filePath; }

private:
    void run (std::stop_token, std::unique_ptr<StudioPlan>);

    const std::string filePath;
    const double rate, start, end;
    std::atomic<float> done { 0.0f };
    std::atomic<bool> finished { false };
    bool success = false;
    float highest = 0.0f;
    std::jthread thread;
};
} // namespace c1202
