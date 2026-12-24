#pragma once

#include "BoundPanel.h"
#include "EffectList.h"

namespace c1202::ui
{
// Une colonne du mixeur. Toutes ont les mêmes sections, à la même hauteur, pour se lire en ligne :
//
//   entrée ▸ effets VST ▸ départs ▸ tonalité ▸ sorties A1..B3 ▸ pan, mute, solo ▸ fader ▸ nom
//
// Les sections de hauteur fixe sont remplies par les classes dérivées. Les effets et le fader se
// partagent la hauteur restante.
class MixerColumn : public BoundPanel
{
public:
    static constexpr int kMinWidth = 88, kMaxWidth = 150;

    void refresh() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;

    EffectList effects;

protected:
    MixerColumn (ConsoleController&, PluginHost&, PluginWindows&, const juce::String& columnName, juce::Colour tint,
                 RackId, std::optional<RackId> postFader = {}, int meterColumns = 2, juce::Colour faderCap = juce::Colour (0xffd5d8dc));

    struct Sections { juce::Rectangle<int> input, sends, tone, routes, pan, lights; };
    virtual void layOut (Sections) = 0;

    static constexpr int kSendRow = 19;
    // Colonne sans entrée, ou dont l'entrée n'existe pas dans cette édition de Voicemeeter : estompée,
    // sauf le choix de l'entrée.
    void showInput (juce::TextButton&, int strip);
    void setIdle (bool);
    static void place (juce::Rectangle<int> row, std::initializer_list<juce::Component*>); // côte à côte, à largeur égale

    Fader fader;
    BarMeter meter;
    juce::Label value, name;
    const juce::Colour tint;

private:
    std::array<int, 6> separators {};
    bool idle = false;
    int sectionsTop = 0;
};

class ChannelColumn final : public MixerColumn
{
public:
    ChannelColumn (ConsoleController&, PluginHost&, PluginWindows&, int channel);
    void refresh() override;

private:
    struct Routes { size_t ch; template <typename S> auto& operator() (S& s) const { return s.channels[ch].routes; } };
    void layOut (Sections) override;

    const int channel;
    const bool stereo;
    juce::TextButton input;
    LedButton pad, lowCut, usb, pre, mute, solo, pfl;
    SendBar aux;
    std::array<std::unique_ptr<SendBar>, kNumFxBuses> fx;
    LabelledKnob gain, high, mid, low, pan;
    Led peak;
    juce::uint32 peakSince = 0;
    RouteButtons<Routes> routes;
};

class UsbColumn final : public MixerColumn
{
public:
    UsbColumn (ConsoleController&, PluginHost&, PluginWindows&);
    void refresh() override;

private:
    struct Routes { template <typename S> auto& operator() (S& s) const { return s.usbReturn.routes; } };
    void layOut (Sections) override;
    juce::TextButton input;
    LedButton mute;
    RouteButtons<Routes> routes;
};

// Bus d'effets : les départs FX des voies y arrivent, le fader dose le retour dans le mixage.
class FxColumn final : public MixerColumn
{
public:
    FxColumn (ConsoleController&, PluginHost&, PluginWindows&, int bus);
    void refresh() override;

private:
    struct Routes { size_t bus; template <typename S> auto& operator() (S& s) const { return s.fx[bus].routes; } };
    void layOut (Sections) override;
    std::optional<size_t> builtInSlot() const;

    const int bus;
    juce::Label input;
    SendBar toAux;
    LabelledKnob send, parameter; // parameter : celui du premier effet interne du bus
    LedButton mute;
    RouteButtons<Routes> routes;
};

class MasterColumn final : public MixerColumn
{
public:
    MasterColumn (ConsoleController&, PluginHost&, PluginWindows&);
    void refresh() override;
    void paint (juce::Graphics&) override;

private:
    void layOut (Sections) override;
    juce::TextButton output;
    SendBar auxSend, phones;
    LedButton phantom, bypassAll, mute;
    Led power { "POWER", colour::ledGreen };
    juce::Rectangle<int> badge;
};

// Les huit bus : niveau, mute, et rôle (sortie principale, casque, AUX).
class BusPanel final : public BoundPanel
{
public:
    static constexpr int kWidth = 146;
    explicit BusPanel (ConsoleController&);
    void refresh() override;
    void resized() override;
    void paint (juce::Graphics&) override;

    static juce::PopupMenu roleMenu (ConsoleController&, int bus);

private:
    struct Row
    {
        juce::TextButton name;
        std::unique_ptr<Knob> gain;
        std::unique_ptr<LedButton> mute;
        LedMeter meter { 2 };
    };
    std::array<Row, kNumBuses> rows;
};
} // namespace c1202::ui
