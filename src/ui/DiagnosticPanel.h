#pragma once

#include "BoundPanel.h"

namespace c1202::ui
{
// Assistant affiché tant que le moteur de routage n'est pas prêt : ce qui ne va pas, et le bouton
// qui le répare. Il ne s'efface que lorsque la connexion est établie.
class DiagnosticPanel final : public juce::Component, private juce::Timer
{
public:
    explicit DiagnosticPanel (ConsoleController&);
    ~DiagnosticPanel() override;

    void setDismissable (bool); // ouvert à la demande, alors que tout fonctionne
    void visibilityChanged() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override {} // la console derrière ne réagit pas

private:
    class Worker;
    void timerCallback() override;
    void update (std::vector<DiagnosticItem>);
    void perform (RepairAction);

    ConsoleController& console;
    std::unique_ptr<Worker> worker;
    std::vector<DiagnosticItem> items;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    juce::TextButton close { "Fermer" };
    juce::Rectangle<int> card;
    std::vector<juce::Rectangle<int>> itemAreas;
};
} // namespace c1202::ui
