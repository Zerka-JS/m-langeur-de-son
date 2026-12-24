// Charge et analyse les fichiers audio en arrière-plan, pour les platines et le studio. Un fichier déjà
// en mémoire n'est jamais relu.
#pragma once

#include "core/media/AudioAnalysis.h"

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace c1202
{
struct Media
{
    enum class State { loading, ready, failed };

    std::string path;
    std::atomic<State> state { State::loading };
    std::atomic<float> progress { 0.0f }; // lecture du fichier, 0..1

    // Valables une fois `state` sorti de `loading`.
    std::shared_ptr<const AudioData> audio;
    AudioAnalysis analysis;
    std::string error;

    bool isReady() const noexcept { return state.load (std::memory_order_acquire) == State::ready; }
    bool hasFailed() const noexcept { return state.load (std::memory_order_acquire) == State::failed; }
};

// Décode un fichier entier. Séparé pour que cette couche, et ses tests, ignorent JUCE.
using AudioDecoder = std::function<std::shared_ptr<const AudioData> (const std::string& path, std::string& error, std::atomic<float>& progress, const std::atomic<bool>& cancelled)>;

class MediaPool
{
public:
    explicit MediaPool (AudioDecoder);
    ~MediaPool();

    // Revient aussitôt. `urgent` : passe devant les autres (une platine attend).
    std::shared_ptr<const Media> request (const std::string& path, bool urgent = false);

private:
    void run (std::stop_token);

    AudioDecoder decode;
    std::atomic<bool> cancelled { false };
    std::mutex mutex;
    std::condition_variable_any wake;
    std::deque<std::shared_ptr<Media>> waiting;
    std::unordered_map<std::string, std::weak_ptr<Media>> known;
    std::vector<std::jthread> workers;
};
} // namespace c1202
