#include "SimulatedBackend.h"

#include <chrono>
#include <cmath>

namespace c1202
{
SimulatedBackend::SimulatedBackend (RouterLayout l) : layout (l)
{
    delays.buffers  = { 1024, 512, 512, 0 };
    const auto card = [] (const char* name, AudioDriver driver) { return DevicePath { name, driver, { std::string ("mme:") + name, std::string ("wdm:") + name, {}, {} } }; };
    used.inputs[0]  = card ("Micro (démonstration)", AudioDriver::mme);
    used.outputs[0] = card ("Casque (démonstration)", AudioDriver::wdm);
    used.outputs[1] = card ("Haut-parleurs (démonstration)", AudioDriver::mme);
}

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
    s.engineName = "Simulation";
    s.message    = "Aucun son réel : signaux de test générés en interne.";
    s.sampleRate = mix.sampleRate();
    s.blockSize  = mix.blockSize();
    s.layout     = layout;
    return s;
}

std::vector<DiagnosticItem> SimulatedBackend::diagnose()
{
    return { { DiagnosticItem::Severity::info, "Mode simulation", "Lancé avec --demo : aucun moteur audio réel n'est utilisé.", RepairAction::none } };
}

void SimulatedBackend::run (std::stop_token token)
{
    constexpr double kRate = 48000.0;
    std::vector<std::array<float, EngineTiming::kMaxBuffer>> in ((size_t) RouterMixEngine::kNumInputs), out ((size_t) RouterMixEngine::kNumOutputs);
    std::vector<const float*> inputs;
    std::vector<float*> outputs;
    for (auto& b : in) inputs.push_back (b.data());
    for (auto& b : out) outputs.push_back (b.data());

    std::array<double, kNumStrips> phase {};
    double time = 0.0;
    auto next = std::chrono::steady_clock::now();
    while (! token.stop_requested())
    {
        const int n = block;
        for (int i = 0; i < n; ++i)
        {
            time += 1.0 / kRate;
            for (size_t s = 0; s < phase.size(); ++s)
            {
                // Une note par strip, avec une enveloppe rythmique pour animer les afficheurs.
                phase[s] += 110.0 * std::pow (2.0, (double) s * 3.0 / 12.0) / kRate;
                phase[s] -= std::floor (phase[s]);
                const double beat = std::fmod (time * (1.0 + 0.25 * (double) s), 1.0);
                const auto x = (float) (0.2 * std::exp (-4.0 * beat) * std::sin (6.283185307179586 * phase[s]));
                in[s * 2][(size_t) i] = in[s * 2 + 1][(size_t) i] = x;
            }
        }
        mix.process (inputs.data(), outputs.data(), n, kRate);
        next += std::chrono::duration_cast<std::chrono::steady_clock::duration> (std::chrono::duration<double> (n / kRate));
        std::this_thread::sleep_until (next);
    }
}
} // namespace c1202
