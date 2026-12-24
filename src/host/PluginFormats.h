#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace c1202
{
#if JUCE_PLUGINHOST_VST
inline constexpr bool kVst2Supported = true;
#else
inline constexpr bool kVst2Supported = false; // compilé sans le SDK VST2, voir docs/BUILD.md
#endif

inline void addHostedFormats (juce::AudioPluginFormatManager& manager)
{
    manager.addFormat (std::make_unique<juce::VST3PluginFormat>());
   #if JUCE_PLUGINHOST_VST
    manager.addFormat (std::make_unique<juce::VSTPluginFormat>());
   #endif
}
} // namespace c1202
