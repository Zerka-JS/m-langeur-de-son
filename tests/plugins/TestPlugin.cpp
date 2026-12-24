// Plugin VST3 de test : gain ×0,5, latence réelle et déclarée de 64 échantillons, état enregistré.
#include <juce_audio_processors/juce_audio_processors.h>

class TestPlugin final : public juce::AudioProcessor
{
public:
    static constexpr int kLatency = 64;

    TestPlugin() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                                    .withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
        addParameter (gain = new juce::AudioParameterFloat (juce::ParameterID ("gain", 1), "Gain", 0.0f, 1.0f, 0.5f));
        setLatencySamples (kLatency);
    }

    void prepareToPlay (double, int maxBlock) override
    {
        delay.setSize (2, maxBlock + kLatency);
        delay.clear();
    }
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override
    {
        const int n = audio.getNumSamples();
        for (int ch = 0; ch < std::min (2, audio.getNumChannels()); ++ch)
        {
            auto* line = delay.getWritePointer (ch);
            juce::FloatVectorOperations::copyWithMultiply (line + kLatency, audio.getReadPointer (ch), gain->get(), n);
            juce::FloatVectorOperations::copy (audio.getWritePointer (ch), line, n);
            std::copy (line + n, line + n + kLatency, line);
        }
    }

    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Console Test"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& state) override { juce::MemoryOutputStream (state, false).writeFloat (gain->get()); }
    void setStateInformation (const void* data, int size) override { *gain = juce::MemoryInputStream (data, (size_t) size, false).readFloat(); }

private:
    juce::AudioParameterFloat* gain = nullptr;
    juce::AudioBuffer<float> delay;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestPlugin(); }
