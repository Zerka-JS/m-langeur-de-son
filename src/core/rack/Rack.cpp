#include "Rack.h"

#include <algorithm>

namespace c1202
{
void Rack::setEntries (std::vector<Entry> entries)
{
    // Un slot nouvellement ajouté doit être prêt avant d'être visible du thread audio ; ceux déjà
    // en place gardent leur état (queues de réverbe, lignes à retard).
    if (maxBlock > 0)
        for (auto& e : entries)
        {
            const bool known = std::any_of (chain.begin(), chain.end(), [&e] (const Entry& c) { return c.slot == e.slot; });
            if (! known)
                e.slot->prepare (rate, maxBlock);
        }

    chain = std::move (entries);
    empty.store (chain.empty());
    latency.store (computeLatency());
    if (maxBlock > 0)
        plan.publish (buildPlan());
}

void Rack::prepare (double sampleRate, int maxBlockSize)
{
    rate     = sampleRate;
    maxBlock = maxBlockSize;
    active.prepare (sampleRate);
    active.snap (bypassed.load() ? 0.0f : 1.0f);
    for (auto& e : chain)
        e.slot->prepare (sampleRate, maxBlockSize);
    latency.store (computeLatency());
    plan.publish (buildPlan());
}

void Rack::service()
{
    plan.collect();
    if (maxBlock > 0 && computeLatency() != latency.load())
    {
        latency.store (computeLatency());
        plan.publish (buildPlan());
    }
}

int Rack::computeLatency() const noexcept
{
    int total = 0, stage = 0;
    for (size_t i = 0; i < chain.size(); ++i)
    {
        if (i == 0 || ! chain[i].parallel)
        {
            total += stage;
            stage = 0;
        }
        stage = std::max (stage, chain[i].slot->latencySamples());
    }
    return std::min (total + stage, kMaxCompensatedLatency);
}

std::unique_ptr<Rack::Plan> Rack::buildPlan() const
{
    auto p = std::make_unique<Plan>();
    for (size_t i = 0; i < chain.size(); ++i)
    {
        if (i == 0 || ! chain[i].parallel)
            p->stages.emplace_back();
        Branch branch;
        branch.slot = chain[i].slot;
        p->stages.back().branches.push_back (std::move (branch));
    }

    for (auto& stage : p->stages)
    {
        if (stage.branches.size() < 2)
            continue; // un étage en série se traite sur place
        int slowest = 0;
        for (auto& b : stage.branches)
            slowest = std::max (slowest, b.slot->latencySamples());
        for (auto& b : stage.branches)
        {
            b.alignment = slowest - b.slot->latencySamples();
            for (size_t ch = 0; ch < 2; ++ch)
            {
                b.delay[ch].prepare (b.alignment);
                b.buffer[ch].assign ((size_t) maxBlock, 0.0f);
            }
        }
    }

    p->latency = computeLatency();
    for (size_t ch = 0; ch < 2; ++ch)
    {
        p->dryDelay[ch].prepare (p->latency);
        p->dry[ch].assign ((size_t) maxBlock, 0.0f);
        p->input[ch].assign ((size_t) maxBlock, 0.0f);
    }
    return p;
}

bool Rack::process (float* const* stereo, int numSamples) noexcept
{
    auto* p = plan.acquire();
    if (p == nullptr || p->stages.empty() || numSamples > (int) p->dry[0].size())
        return false;

    for (size_t ch = 0; ch < 2; ++ch)
    {
        std::copy_n (stereo[ch], numSamples, p->dry[ch].data());
        p->dryDelay[ch].process (p->dry[ch].data(), numSamples, p->latency);
    }

    active.setTarget (bypassed.load (std::memory_order_relaxed) ? 0.0f : 1.0f);
    if (active.value() == 0.0f && ! active.isSmoothing())
    {
        for (size_t ch = 0; ch < 2; ++ch)
            std::copy_n (p->dry[ch].data(), numSamples, stereo[ch]);
        load.store (0.0f, std::memory_order_relaxed);
        return true;
    }

    float total = 0.0f;
    for (auto& stage : p->stages)
    {
        if (stage.branches.size() == 1)
        {
            stage.branches[0].slot->process (stereo, numSamples);
            total += stage.branches[0].slot->cpuLoad();
            continue;
        }

        for (size_t ch = 0; ch < 2; ++ch)
        {
            std::copy_n (stereo[ch], numSamples, p->input[ch].data());
            std::fill_n (stereo[ch], numSamples, 0.0f);
        }
        // Moyenne des branches : des branches identiques redonnent exactement le gain unité.
        const float gain = 1.0f / static_cast<float> (stage.branches.size());
        for (auto& b : stage.branches)
        {
            float* channels[2] { b.buffer[0].data(), b.buffer[1].data() };
            for (size_t ch = 0; ch < 2; ++ch)
                std::copy_n (p->input[ch].data(), numSamples, channels[ch]);
            b.slot->process (channels, numSamples);
            total += b.slot->cpuLoad();
            for (size_t ch = 0; ch < 2; ++ch)
            {
                b.delay[ch].process (channels[ch], numSamples, b.alignment);
                for (int i = 0; i < numSamples; ++i)
                    stereo[ch][i] += channels[ch][i] * gain;
            }
        }
    }
    load.store (total, std::memory_order_relaxed);

    if (active.isSmoothing())
        for (int i = 0; i < numSamples; ++i)
        {
            const float a = active.next();
            for (size_t ch = 0; ch < 2; ++ch)
                stereo[ch][i] = p->dry[ch][(size_t) i] + (stereo[ch][i] - p->dry[ch][(size_t) i]) * a;
        }
    return true;
}
} // namespace c1202
