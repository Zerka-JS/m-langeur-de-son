#include "DiagnosticPanel.h"

namespace c1202::ui
{
// diagnose() peut attendre une réponse du système (service audio, base de registre) : il tourne à part.
class DiagnosticPanel::Worker final : public juce::Thread
{
public:
    explicit Worker (DiagnosticPanel& p) : juce::Thread ("Diagnostic"), backend (p.console.backend()), target (&p) { startThread(); }
    ~Worker() override { stopThread (10000); }

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            juce::MessageManager::callAsync ([safe = target, items = backend.diagnose()]() mutable
            {
                if (safe != nullptr)
                    safe->update (std::move (items));
            });
            wait (1500);
        }
    }
    IAudioRouterBackend& backend;
    juce::Component::SafePointer<DiagnosticPanel> target;
};

namespace
{
juce::String actionText (RepairAction a)
{
    switch (a)
    {
        case RepairAction::launchEngine:            return utf8 ("Démarrer");
        case RepairAction::showEngine:              return "Afficher Voicemeeter";
        case RepairAction::restartAudioEngine:      return "Relancer l'audio";
        case RepairAction::openDownloadPage:        return utf8 ("Page de téléchargement");
        case RepairAction::openSystemSoundSettings: return utf8 ("Réglages du son");
        case RepairAction::none:                    break;
    }
    return {};
}
} // namespace

DiagnosticPanel::DiagnosticPanel (ConsoleController& c) : console (c)
{
    addChildComponent (close);
    close.onClick = [this] { setVisible (false); };
    startTimerHz (2);
}

DiagnosticPanel::~DiagnosticPanel() = default;

void DiagnosticPanel::setDismissable (bool d) { close.setVisible (d); }

void DiagnosticPanel::visibilityChanged()
{
    if (! isVisible())
        worker.reset();
    else if (worker == nullptr)
        worker = std::make_unique<Worker> (*this);
}

void DiagnosticPanel::timerCallback()
{
    if (isVisible())
        repaint (card.withHeight (90)); // message d'état
}

void DiagnosticPanel::update (std::vector<DiagnosticItem> newItems)
{
    const auto same = std::equal (items.begin(), items.end(), newItems.begin(), newItems.end(), [] (const auto& a, const auto& b)
                                  { return a.severity == b.severity && a.title == b.title && a.detail == b.detail && a.action == b.action; });
    if (same)
        return;
    items = std::move (newItems);
    buttons.clear();
    for (const auto& item : items)
    {
        buttons.push_back (std::make_unique<juce::TextButton> (actionText (item.action)));
        buttons.back()->onClick = [this, action = item.action] { perform (action); };
        buttons.back()->setColour (juce::TextButton::buttonColourId, colour::accent.darker (0.4f));
        addChildComponent (*buttons.back());
        buttons.back()->setVisible (item.action != RepairAction::none);
    }
    resized();
    repaint();
}

void DiagnosticPanel::perform (RepairAction action)
{
    if (! console.backend().repair (action) && action == RepairAction::openDownloadPage)
        juce::URL ("https://voicemeeter.com/").launchInDefaultBrowser();
}

void DiagnosticPanel::resized()
{
    constexpr int kItemHeight = 62;
    card = getLocalBounds().withSizeKeepingCentre (std::min (700, getWidth() - 40), std::min (getHeight() - 30, 130 + kItemHeight * std::max (1, (int) items.size())));
    auto area = card.reduced (24, 16);
    area.removeFromTop (76);
    close.setBounds (area.removeFromBottom (28).removeFromRight (100));
    itemAreas.clear();
    for (size_t i = 0; i < items.size(); ++i)
    {
        itemAreas.push_back (area.removeFromTop (kItemHeight));
        buttons[i]->setBounds (itemAreas.back().removeFromRight (180).withSizeKeepingCentre (180, 28));
        if (! buttons[i]->isVisible())
            itemAreas.back() = itemAreas.back().withTrimmedRight (-180);
    }
}

void DiagnosticPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xd0101214));
    g.setColour (colour::section);
    g.fillRoundedRectangle (card.toFloat(), 8.0f);
    g.setColour (colour::line);
    g.drawRoundedRectangle (card.toFloat(), 8.0f, 1.0f);

    auto area = card.reduced (24, 16);
    g.setColour (colour::silkscreen);
    g.setFont (font (20.0f, true));
    g.drawText (utf8 (console.status().isConnected() ? "Moteur audio" : "En attente du moteur audio"), area.removeFromTop (28), juce::Justification::centredLeft);
    g.setColour (colour::dim);
    g.setFont (font (13.0f));
    g.drawFittedText (utf8 (console.status().message), area.removeFromTop (40), juce::Justification::topLeft, 2);

    for (size_t i = 0; i < itemAreas.size(); ++i)
    {
        using Severity = DiagnosticItem::Severity;
        auto row = itemAreas[i];
        const auto tint = items[i].severity == Severity::ok ? colour::ledGreen : items[i].severity == Severity::error ? colour::ledRed
                        : items[i].severity == Severity::warning ? colour::ledYellow : colour::ledBlue;
        g.setColour (tint);
        g.fillEllipse (row.removeFromLeft (22).removeFromTop (22).toFloat().withSizeKeepingCentre (9.0f, 9.0f));
        g.setColour (colour::silkscreen);
        g.setFont (font (14.0f, true));
        g.drawText (utf8 (items[i].title), row.removeFromTop (22), juce::Justification::centredLeft);
        g.setColour (colour::dim);
        g.setFont (font (12.5f));
        g.drawFittedText (utf8 (items[i].detail), row.withTrimmedRight (10), juce::Justification::topLeft, 2, 0.9f);
    }
}
} // namespace c1202::ui
