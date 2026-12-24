#include "SimulatedBackend.h"

#include <chrono>
#include <cmath>

namespace c1202
{
void SimulatedBackend::start (IRouterAudioProcessor& p)
{
    stop();
    mix.setProcessor (&p);
    running = true;
    thread  = std::jthread ([this] (std::stop_token token) { run (token); });
}

void SimulatedBackend::stop()
{
    thread  = {}; // demande l'arrêt et attend
    running = false;
    mix.setProcessor (nullptr);
}

RouterStatus SimulatedBackend::status() const
{
    RouterStatus s;
    s.state      = running ? RouterState::running : RouterState::stopped;
    s.engineName = layout == kBananaLayout ? "Banana simulé" : "Simulation";
    s.layout     = layout;
    s.message    = "Aucun son réel : signaux de test générés en interne.";
    s.sampleRate = mix.sampleRate();
    s.blockSize  = mix.blockSize();
    return s;
}

std::vector<DiagnosticItem> SimulatedBackend::diagnose()
{
    return { { DiagnosticItem::Severity::info, "Mode simulation", "Lancé avec --demo : aucun moteur audio réel n'est utilisé.", RepairAction::none } };
}

void SimulatedBackend::run (std::stop_token token)
{
    constexpr int kBlock = 480;
    constexpr double kRate = 48000.0;
    std::vector<std::array<float, kBlock>> in ((size_t) RouterMixEngine::kNumInputs), out ((size_t) RouterMixEngine::kNumOutputs);
    std::vector<const float*> inputs;
    std::vector<float*> outputs;
    for (auto& b : in) inputs.push_back (b.data());
    for (auto& b : out) outputs.push_back (b.data());

    std::array<double, kNumStrips> phase {};
    double time = 0.0;
    auto next = std::chrono::steady_clock::now();
    while (! token.stop_requested())
    {
        for (int i = 0; i < kBlock; ++i)
        {
            time += 1.0 / kRate;
            for (size_t s = 0; s < phase.size(); ++s)
            {
                if (! layout.strips[s])
                    continue;
                // Une note par strip, avec une enveloppe rythmique pour animer les afficheurs.
                phase[s] += 110.0 * std::pow (2.0, (double) s * 3.0 / 12.0) / kRate;
                phase[s] -= std::floor (phase[s]);
                const double beat = std::fmod (time * (1.0 + 0.25 * (double) s), 1.0);
                const auto x = (float) (0.2 * std::exp (-4.0 * beat) * std::sin (6.283185307179586 * phase[s]));
                in[s * 2][(size_t) i] = in[s * 2 + 1][(size_t) i] = x;
            }
        }
        mix.process (inputs.data(), outputs.data(), kBlock, kRate);
        next += std::chrono::milliseconds (10);
        std::this_thread::sleep_until (next);
    }
}
} // namespace c1202
