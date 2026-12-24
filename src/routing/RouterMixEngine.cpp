#include "RouterMixEngine.h"

#include "core/util/ScopedNoDenormals.h"

#include <algorithm>

namespace c1202
{
RouterMixEngine::RouterMixEngine() { shared.write (current); }

void RouterMixEngine::setParams (const RouterParams& p) { edit ([&p] (RouterParams& c) { c = p; }); }

RouterParams RouterMixEngine::params() const
{
    const std::scoped_lock lock (mutex);
    return current;
}

RouterLevels RouterMixEngine::readLevels() noexcept
{
    RouterLevels l;
    for (size_t s = 0; s < l.strips.size(); ++s)
        l.strips[s] = { stripMeters[s][0].read(), stripMeters[s][1].read() };
    for (size_t b = 0; b < l.buses.size(); ++b)
        l.buses[b] = { busMeters[b][0].read(), busMeters[b][1].read() };
    return l;
}

void RouterMixEngine::process (const float* const* inputs, float* const* outputs, int numSamples, double sampleRate) noexcept
{
    const ScopedNoDenormals noDenormals;
    if (sampleRate != rate.load (std::memory_order_relaxed))
    {
        for (auto& g : stripGain) g.prepare (sampleRate);
        for (auto& g : busGain) g.prepare (sampleRate);
        for (auto& row : routeGain)
            for (auto& g : row) g.prepare (sampleRate);
        rate.store (sampleRate, std::memory_order_relaxed);
    }
    lastBlock.store (numSamples, std::memory_order_relaxed);

    for (int offset = 0; offset < numSamples; offset += kChunk)
        processChunk (inputs, outputs, offset, std::min (kChunk, numSamples - offset));
    blocks.fetch_add (1, std::memory_order_relaxed);
}

void RouterMixEngine::processChunk (const float* const* inputs, float* const* outputs, int offset, int n) noexcept
{
    const auto& p      = shared.read();
    const auto audible = audibleStrips (p.strips);
    const double sr    = rate.load (std::memory_order_relaxed);
    auto* console      = processor.load (std::memory_order_acquire);

    StripBlock stripBlock;
    stripBlock.numSamples = n;
    stripBlock.sampleRate = sr;
    for (size_t s = 0; s < strips.size(); ++s)
    {
        for (size_t side = 0; side < 2; ++side)
        {
            if (const auto* in = inputs[s * 2 + side])
                std::copy_n (in + offset, n, strips[s][side].data());
            else
                std::fill_n (strips[s][side].data(), n, 0.0f);
            stripBlock.channels[s][side] = strips[s][side].data();
        }
        stripBlock.faderGain[s] = faderGain (p.strips[s].gainDb);
        stripBlock.audible[s]   = audible[s];
    }
    if (console != nullptr)
        console->processStrips (stripBlock);

    for (auto& bus : buses)
        for (auto& side : bus)
            std::fill_n (side.data(), n, 0.0f);

    for (size_t s = 0; s < strips.size(); ++s)
    {
        stripGain[s].setTarget (audible[s] ? stripBlock.faderGain[s] : 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const float g = stripGain[s].next();
            strips[s][0][(size_t) i] *= g;
            strips[s][1][(size_t) i] *= g;
        }
        for (size_t side = 0; side < 2; ++side)
            stripMeters[s][side].push (strips[s][side].data(), n);

        for (size_t b = 0; b < buses.size(); ++b)
        {
            auto& route = routeGain[s][b];
            route.setTarget (p.strips[s].routes[b] ? 1.0f : 0.0f);
            if (! route.isSmoothing() && route.value() == 0.0f)
                continue;
            for (int i = 0; i < n; ++i)
            {
                const float g = route.next();
                buses[b][0][(size_t) i] += strips[s][0][(size_t) i] * g;
                buses[b][1][(size_t) i] += strips[s][1][(size_t) i] * g;
            }
        }
    }

    BusBlock busBlock;
    busBlock.numSamples = n;
    busBlock.sampleRate = sr;
    for (size_t b = 0; b < buses.size(); ++b)
        for (size_t side = 0; side < 2; ++side)
            busBlock.channels[b][side] = buses[b][side].data();
    if (console != nullptr)
        console->processBuses (busBlock);

    for (size_t b = 0; b < buses.size(); ++b)
    {
        busGain[b].setTarget (p.buses[b].mute ? 0.0f : faderGain (p.buses[b].gainDb));
        for (int i = 0; i < n; ++i)
        {
            const float g = busGain[b].next();
            buses[b][0][(size_t) i] *= g;
            buses[b][1][(size_t) i] *= g;
        }
        for (size_t side = 0; side < 2; ++side)
        {
            busMeters[b][side].push (buses[b][side].data(), n);
            if (auto* out = outputs[b * 2 + side])
                std::copy_n (buses[b][side].data(), n, out + offset);
        }
    }
}
} // namespace c1202
