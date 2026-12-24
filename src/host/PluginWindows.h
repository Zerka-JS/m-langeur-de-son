// Fenêtres des interfaces natives des plugins. Une par plugin, toujours fermée avant lui.
#pragma once

#include "HostedPlugin.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

namespace c1202
{
class PluginWindows
{
public:
    void show (IRackEffect&, const juce::String& title); // sans effet pour un effet interne
    void rename (IRackEffect&, const juce::String& title); // l'effet a changé de colonne
    void close (IRackEffect& effect) { windows.erase (&effect); }
    void closeAll() { windows.clear(); }
    bool isOpen (IRackEffect& effect) const { return windows.contains (&effect); }

private:
    class Window;
    std::map<IRackEffect*, std::unique_ptr<juce::DocumentWindow>> windows;
};
} // namespace c1202
