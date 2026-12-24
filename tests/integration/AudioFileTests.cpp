// Lecture des formats audio, avec de vrais fichiers.
#include <doctest/doctest.h>

#include "host/AudioFiles.h"

#include <juce_audio_formats/juce_audio_formats.h>

using namespace c1202;

namespace
{
std::shared_ptr<const AudioData> decode (const juce::File& file, std::string& error)
{
    std::atomic<float> progress { 0.0f };
    const std::atomic<bool> cancelled { false };
    return audiofiles::decoder() (file.getFullPathName().toStdString(), error, progress, cancelled);
}

// Fréquence d'un son pur, par ses passages à zéro, bords exclus.
double pitch (const AudioData& audio)
{
    const auto& x = audio.channels[0];
    int crossings = 0;
    size_t first = 0, last = 0;
    for (size_t i = x.size() / 5; i < x.size() * 4 / 5; ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
        {
            if (crossings++ == 0)
                first = i;
            last = i;
        }
    return crossings < 2 ? 0.0 : (crossings - 1) * audio.sampleRate / (double) (last - first);
}
} // namespace

TEST_CASE ("fichiers audio : WAV, AIFF, FLAC, OGG et MP3")
{
    const auto folder = juce::File::createTempFile ("console1202-audio");
    folder.createDirectory();
    std::string error;

    juce::AudioBuffer<float> sine (2, 44100);
    for (int i = 0; i < sine.getNumSamples(); ++i)
        for (int c = 0; c < 2; ++c)
            sine.setSample (c, i, 0.5f * (float) std::sin (6.283185307 * 440.0 * i / 44100.0));

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    for (const char* extension : { ".wav", ".aiff", ".flac", ".ogg" })
    {
        CAPTURE (extension);
        const auto file = folder.getChildFile (juce::String::fromUTF8 ("Été à la plage") + extension); // un nom accentué
        auto* format = formats.findFormatForFileExtension (extension);
        REQUIRE (format != nullptr);
        {
            std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
            const auto writer = format->createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (16));
            REQUIRE (writer != nullptr);
            REQUIRE (writer->writeFromAudioSampleBuffer (sine, 0, sine.getNumSamples()));
        }
        CHECK (audiofiles::canRead (file));
        const auto audio = decode (file, error);
        REQUIRE (audio != nullptr);
        CHECK (audio->sampleRate == 44100.0);
        CHECK (audio->channels[1].size() == audio->channels[0].size());
        CHECK (audio->seconds() == doctest::Approx (1.0).epsilon (0.01));
        CHECK (pitch (*audio) == doctest::Approx (440.0).epsilon (0.002));
    }

    const juce::File mp3 (juce::String::fromUTF8 (C1202_TEST_DATA "/la440.mp3"));
    CHECK (audiofiles::canRead (mp3));
    const auto audio = decode (mp3, error);
    REQUIRE (audio != nullptr);
    CHECK (audio->channels[1].empty()); // mono : un seul côté en mémoire
    CHECK (audio->seconds() == doctest::Approx (0.5).epsilon (0.2)); // le MP3 ajoute un peu de silence aux bords
    CHECK (pitch (*audio) == doctest::Approx (440.0).epsilon (0.002));

    // Une erreur est toujours expliquée, jamais un plantage.
    CHECK (decode (folder.getChildFile ("absent.wav"), error) == nullptr);
    CHECK (error == "Fichier introuvable.");
    for (const char* name : { "faux.mp3", "faux.wav", "faux.flac" })
    {
        CAPTURE (name);
        error.clear();
        const auto fake = folder.getChildFile (name);
        fake.replaceWithText ("Ceci n'est pas de la musique. ");
        CHECK (decode (fake, error) == nullptr);
        CHECK (! error.empty());
    }
    CHECK (! audiofiles::canRead (folder.getChildFile ("notes.txt")));
    folder.deleteRecursively();
}
