// Lecture des fichiers audio par JUCE : WAV, AIFF, FLAC, Ogg Vorbis, MP3, et les formats de Windows
// (AAC, WMA) quand le système les propose.
#pragma once

#include "control/MediaPool.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace c1202::audiofiles
{
AudioDecoder decoder();
juce::String wildcard(); // « *.wav;*.mp3;... », pour les sélecteurs de fichiers
bool canRead (const juce::File&); // d'après l'extension
} // namespace c1202::audiofiles
