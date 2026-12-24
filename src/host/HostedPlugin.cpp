#include "HostedPlugin.h"

namespace c1202
{
HostedPlugin::HostedPlugin (std::unique_ptr<juce::AudioPluginInstance> p) : plugin (std::move (p))
{
    plugin->addListener (this);
    plugin->setPlayHead (this);
    plugin->enableAllBuses();

    // Stéréo en entrée et en sortie principales ; les autres bus (sidechain, sorties séparées) sont
    // coupés si le plugin l'accepte. Sinon on garde sa disposition, et process() s'y adapte.
    auto wanted = plugin->getBusesLayout();
    for (auto* buses : { &wanted.inputBuses, &wanted.outputBuses })
        for (int i = 0; i < buses->size(); ++i)
            buses->set (i, i == 0 ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled());
    if (! plugin->setBusesLayout (wanted))
        plugin->disableNonMainBuses();
}

HostedPlugin::~HostedPlugin()
{
    plugin->removeListener (this);
    plugin->setPlayHead (nullptr);
    plugin->releaseResources();
}

void HostedPlugin::prepare (double sampleRate, int maxBlockSize)
{
    rate = sampleRate;
    plugin->releaseResources();
    plugin->setNonRealtime (false);
    plugin->setRateAndBufferSizeDetails (sampleRate, maxBlockSize);
    plugin->prepareToPlay (sampleRate, maxBlockSize);
    buffer.setSize (std::max ({ 2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels() }), maxBlockSize);
    midi.ensureSize (2048);
    latency.store (plugin->getLatencySamples(), std::memory_order_relaxed);
}

void HostedPlugin::process (float* const* stereo, int numSamples) noexcept
{
    // Le thread audio n'attend jamais : si le plugin est en train d'être reconfiguré, ce bloc passe tel quel.
    const juce::ScopedTryLock lock (plugin->getCallbackLock());
    if (! lock.isLocked() || plugin->isSuspended() || numSamples > buffer.getNumSamples())
        return;

    const int inputs = plugin->getMainBusNumInputChannels(), outputs = plugin->getMainBusNumOutputChannels();
    juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), numSamples);
    block.clear();
    if (inputs == 1)
    {
        block.addFrom (0, 0, stereo[0], numSamples, 0.5f);
        block.addFrom (0, 0, stereo[1], numSamples, 0.5f);
    }
    else if (inputs >= 2)
        for (int ch = 0; ch < 2; ++ch)
            block.copyFrom (ch, 0, stereo[ch], numSamples);

    midi.clear();
    try
    {
        plugin->processBlock (block, midi);
    }
    catch (...)
    {
        return; // une exception C++ ne doit pas remonter jusqu'au pilote audio
    }
    samplePosition += numSamples;

    if (outputs > 0)
        for (int ch = 0; ch < 2; ++ch)
            juce::FloatVectorOperations::copy (stereo[ch], block.getReadPointer (std::min (ch, outputs - 1)), numSamples);
}

std::string HostedPlugin::saveState()
{
    juce::MemoryBlock state;
    plugin->getStateInformation (state);
    return juce::Base64::toBase64 (state.getData(), state.getSize()).toStdString();
}

bool HostedPlugin::restoreState (const std::string& base64)
{
    juce::MemoryOutputStream state;
    if (! juce::Base64::convertFromBase64 (state, juce::String (base64)))
        return false;
    plugin->setStateInformation (state.getData(), (int) state.getDataSize());
    return true;
}

void HostedPlugin::audioProcessorChanged (juce::AudioProcessor* p, const ChangeDetails& details)
{
    if (details.latencyChanged)
        latency.store (p->getLatencySamples(), std::memory_order_relaxed);
}

// Pas de transport dans une console : on annonce une lecture continue à 120 BPM, pour que les effets
// calés sur le tempo fonctionnent.
juce::Optional<juce::AudioPlayHead::PositionInfo> HostedPlugin::getPosition() const
{
    constexpr double bpm = 120.0;
    const double seconds = (double) samplePosition / rate;
    PositionInfo info;
    info.setIsPlaying (true);
    info.setBpm (bpm);
    info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
    info.setTimeInSamples (samplePosition);
    info.setTimeInSeconds (seconds);
    info.setPpqPosition (seconds * bpm / 60.0);
    return info;
}
} // namespace c1202
