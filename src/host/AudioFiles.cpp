#include "AudioFiles.h"

namespace c1202::audiofiles
{
namespace
{
// Les morceaux sont gardés entiers en mémoire : au-delà, mieux vaut un message qu'un ordinateur à genoux.
constexpr double kMaxBytes = 3.0e9;
constexpr int kBlock = 65536;

juce::AudioFormatManager& formats()
{
    static const auto manager = []
    {
        auto m = std::make_unique<juce::AudioFormatManager>();
        m->registerBasicFormats();
        return m;
    }();
    return *manager;
}

std::shared_ptr<const AudioData> decode (const std::string& path, std::string& error, std::atomic<float>& progress, const std::atomic<bool>& cancelled)
{
    const auto name = juce::String::fromUTF8 (path.c_str());
    const auto fail = [&error] (const char* text) { error = text; return nullptr; };
    if (! juce::File::isAbsolutePath (name) || ! juce::File (name).existsAsFile())
        return fail ("Fichier introuvable.");
    const std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (juce::File (name)));
    if (reader == nullptr || reader->numChannels == 0 || ! (reader->sampleRate > 0.0))
        return fail ("Format non reconnu ou fichier abîmé.");
    if (reader->lengthInSamples <= 0)
        return fail ("Fichier vide.");
    const int channels = std::min (2, (int) reader->numChannels);
    if ((double) reader->lengthInSamples * channels * sizeof (float) > kMaxBytes)
        return fail ("Fichier trop long : deux heures au maximum.");

    try
    {
        auto audio = std::make_shared<AudioData>();
        audio->sampleRate = reader->sampleRate;
        const auto length = (size_t) reader->lengthInSamples;
        for (int c = 0; c < channels; ++c)
            audio->channels[(size_t) c].resize (length);
        for (size_t at = 0; at < length; at += kBlock)
        {
            if (cancelled.load (std::memory_order_relaxed))
                return nullptr;
            const int count = (int) std::min<size_t> (kBlock, length - at);
            float* targets[2] { audio->channels[0].data() + at, channels > 1 ? audio->channels[1].data() + at : nullptr };
            reader->read (targets, channels, (juce::int64) at, count);
            for (int c = 0; c < channels; ++c)
                for (int i = 0; i < count; ++i)
                    if (float& x = targets[c][i]; ! std::isfinite (x)) // un fichier flottant abîmé ne doit pas atteindre les effets
                        x = 0.0f;
            progress.store ((float) at / (float) length, std::memory_order_relaxed);
        }
        return audio;
    }
    catch (const std::bad_alloc&)
    {
        return fail ("Mémoire insuffisante pour ce fichier.");
    }
}
} // namespace

AudioDecoder decoder()
{
    formats(); // créé ici, sur le thread de messages
    return decode;
}

juce::String wildcard() { return formats().getWildcardForAllFormats(); }
bool canRead (const juce::File& file) { return file.getFileExtension().isNotEmpty() && formats().findFormatForFileExtension (file.getFileExtension()) != nullptr; }
} // namespace c1202::audiofiles
