// Point d'entrée. Options :
//   --demo          moteur simulé, sans Voicemeeter ni serveur audio (découverte, captures d'écran)
//   --banana        avec --demo : les voies et bus de Voicemeeter Banana
//   --scan-plugin   usage interne : ce processus analyse un seul plugin puis se termine
#include "core/model/SceneSerializer.h"
#include "host/AudioFiles.h"
#include "host/WebFetcher.h"
#include "routing/SimulatedBackend.h"
#include "routing/voicemeeter/VoicemeeterLayout.h"
#include "ui/MainView.h"

#include <Assets.h>

#include <csignal>

namespace c1202
{
namespace
{
// L'application s'est appelée « Console 1202 ». Au premier lancement sous son nom actuel, elle copie ses
// anciens réglages, sans toucher aux originaux. Une copie interrompue ne laisse pas de dossier à moitié rempli.
juce::File dataFolder (bool demo)
{
    const auto root   = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
    const auto folder = root.getChildFile (demo ? "Mixeur2027-demo" : "Mixeur2027");
    if (const auto previous = root.getChildFile ("Console1202"); ! demo && ! folder.exists() && previous.isDirectory())
    {
        const auto copy = root.getChildFile ("Mixeur2027-copie");
        copy.deleteRecursively();
        if (previous.copyDirectoryTo (copy))
            copy.moveFileTo (folder);
    }
    return folder;
}

// Prises du studio et sets des platines : avec la musique de l'utilisateur, faciles à retrouver. Un dossier
// créé sous l'ancien nom sert toujours : les projets y désignent leurs prises.
juce::File recordingsFolder (const juce::File& data, bool demo)
{
    if (demo)
        return data.getChildFile ("Enregistrements");
    const auto music = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    const auto folder = music.getChildFile ("Mixeur 2027"), previous = music.getChildFile ("Console 1202");
    return ! folder.exists() && previous.isDirectory() ? previous : folder;
}

// Textes du sélecteur de fichiers de JUCE, utilisé sous Linux quand ni zenity ni kdialog n'est installé.
constexpr const char* kFrench = R"(language: French
countries: fr be ch ca lu

"Open" = "Ouvrir"
"Save" = "Enregistrer"
"Cancel" = "Annuler"
"Choose" = "Choisir"
"file:" = "nom :"
"New Folder" = "Nouveau dossier"
"Create Folder" = "Créer"
"Please enter the name for the folder" = "Nom du dossier"
"Couldn't create the folder!" = "Impossible de créer le dossier."
"Go up to parent directory" = "Dossier parent"
"Home folder" = "Dossier personnel"
"Desktop" = "Bureau"
"Music" = "Musique"
"Pictures" = "Images"
"File already exists" = "Ce fichier existe déjà"
"There's already a file called: FLNM" = "Il y a déjà un fichier nommé : FLNM"
"Are you sure you want to overwrite it?" = "Voulez-vous le remplacer ?"
"Overwrite" = "Remplacer"
)";

// Fermeture de session Linux ou Ctrl+C : on quitte proprement, en enregistrant.
volatile std::sig_atomic_t stopRequested = 0;
} // namespace

class Application final : public juce::JUCEApplication, private juce::Timer
{
public:
    const juce::String getApplicationName() override { return "Mixeur 2027"; }
    const juce::String getApplicationVersion() override { return MIXEUR2027_VERSION; }

    // Une seule console à la fois : deux instances se disputeraient les inserts et les périphériques
    // virtuels. L'analyse de plugins et la démonstration ne sont pas concernées.
    bool moreThanOneInstanceAllowed() override
    {
        const auto arguments = getCommandLineParameterArray();
        return arguments.contains (PluginScanner::kChildFlag) || arguments.contains ("--demo");
    }
    void anotherInstanceStarted (const juce::String&) override { if (window != nullptr) window->toFront (true); }

    void initialise (const juce::String&) override
    {
        const auto arguments = getCommandLineParameterArray();
        if (const auto exitCode = PluginScanner::runChildIfRequested (arguments))
        {
            setApplicationReturnValue (*exitCode);
            return quit();
        }

        juce::LocalisedStrings::setCurrentMappings (new juce::LocalisedStrings (ui::utf8 (kFrench), false));
        const bool demo = arguments.contains ("--demo");
        folder = dataFolder (demo);
        folder.createDirectory();
        settings = AppSettings::fromJson (settingsFile().loadFileAsString().toStdString());

        backend = demo ? std::make_unique<SimulatedBackend> (arguments.contains ("--banana") ? kBananaLayout.forRouter() : RouterLayout {}) : createPlatformBackend();
        backend->setDeviceAssignments (settings.devices);
        host       = std::make_unique<PluginHost> (folder);
        controller = std::make_unique<ConsoleController> (*backend, *host);
        controller->onEffectAboutToClose = [this] (IRackEffect& e) { pluginWindows.close (e); };

        // Le studio et les platines sont des invités de la console : présents avant que l'audio démarre.
        const auto recordings = recordingsFolder (folder, demo);
        controller->engine().addGuest (djEngine);
        controller->engine().addGuest (studioEngine);
        media  = std::make_unique<MediaPool> (audiofiles::decoder());
        dj     = std::make_unique<DjController> (djEngine, *media);
        studio = std::make_unique<StudioController> (studioEngine, controller->engine(), *media, recordings.getChildFile ("Studio").getFullPathName().toStdString());
        dj->restore (djFile().loadFileAsString().toStdString());
        if (auto disk = studio::fromJson (studioFile().loadFileAsString().toStdString()); disk.project)
            studio->open (std::move (*disk.project));
        else if (studioFile().existsAsFile()) // illisible : mis de côté plutôt qu'écrasé
            studioFile().moveFileTo (folder.getNonexistentChildFile ("studio-illisible", ".json"));
        savedRevision = studio->revision();

        // Témoin d'exécution : s'il est encore là, la session précédente ne s'est pas terminée normalement.
        const bool crashed = runningMarker().existsAsFile();
        runningMarker().create();
        host->setLoadingEnabled (! crashed);
        if (const auto session = scene::fromJson (sessionFile().loadFileAsString().toStdString()))
            controller->loadScene (*session.state, true);

        headphones = std::make_unique<HeadphoneLibrary> (createWebFetcher(), folder.getChildFile ("autoeq").getChildFile ("INDEX.md").getFullPathName().toStdString());
        view = std::make_unique<ui::MainView> (*controller, *studio, *dj, *host, pluginWindows, settings, *headphones, recordings.getChildFile ("Sets DJ"));
        view->onSettingsChanged = [this] { saveSettings(); };
        window = std::make_unique<Window> (*view);
        view->raiseRackWindow();
        controller->start();

        juce::StringArray folders;
        for (const auto& f : settings.pluginFolders)
            folders.add (juce::String::fromUTF8 (f.c_str()));
        // La session est chargée avant l'analyse : au premier lancement, le catalogue était encore vide.
        // Sans fichier analysé (total nul), il n'a rien de nouveau à proposer. Après un arrêt brutal,
        // PluginHost refuse tout chargement tant que l'utilisateur n'a pas donné son accord.
        host->scanner().onProgress = [this]
        {
            if (const auto progress = host->scanner().progress(); ! progress.running && progress.total > 0)
                controller->loadMissingPlugins();
        };
        host->scanner().scan (folders);
        if (crashed)
            offerPluginsAfterCrash();
        for (const int signal : { SIGTERM, SIGINT })
            std::signal (signal, [] (int) { stopRequested = 1; });
        startTimer (kTickMs);
    }

    void shutdown() override
    {
        stopTimer();
        if (controller == nullptr) // processus d'analyse
            return;
        host->scanner().onProgress = nullptr; // l'analyse peut se terminer pendant la fermeture
        saveSession();
        saveSettings();
        controller->stop();
        studio->shutdown(); // garde la prise en cours
        dj->stopRecording();
        saveStudio();
        saveDj();
        pluginWindows.closeAll();
        window.reset();
        view.reset();
        headphones.reset();
        studio.reset();
        dj.reset();
        controller.reset();
        media.reset();
        host.reset();
        backend.reset();
        runningMarker().deleteFile();
    }

    void systemRequestedQuit() override { quit(); }

private:
    class Window final : public juce::DocumentWindow
    {
    public:
        explicit Window (juce::Component& content)
            : juce::DocumentWindow ("Mixeur 2027", ui::colour::chassis, juce::DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&content, true);
            setResizable (true, false);
            setResizeLimits (760, 520, 8000, 4000);

            // Tient dans l'écran, même sur un petit portable.
            auto area = juce::Rectangle<int> (getWidth(), getHeight());
            if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                area = area.withSize (std::min (getWidth(), (int) display->userBounds.getWidth()), std::min (getHeight(), (int) display->userBounds.getHeight() - 30));
            centreWithSize (area.getWidth(), area.getHeight());
            setVisible (true);
            if (auto* peer = getPeer()) // Linux ; sous Windows, l'icône vient du .exe
                peer->setIcon (juce::ImageFileFormat::loadFrom (assets::logo512_png, assets::logo512_pngSize));
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
        // Quand aucune commande n'a le focus, JUCE envoie les touches à la fenêtre.
        bool keyPressed (const juce::KeyPress& key) override { return getContentComponent()->keyPressed (key); }
    };

    juce::File settingsFile() const { return folder.getChildFile ("settings.json"); }
    juce::File sessionFile() const { return folder.getChildFile ("session.json"); }
    juce::File studioFile() const { return folder.getChildFile ("studio.json"); }
    juce::File djFile() const { return folder.getChildFile ("platines.json"); }
    juce::File runningMarker() const { return folder.getChildFile ("session-en-cours"); }

    static void write (const juce::File& file, const std::string& text) { file.replaceWithText (juce::String::fromUTF8 (text.c_str()), false, false, "\n"); }
    void saveSettings() { write (settingsFile(), settings.toJson()); }
    void saveSession() { write (sessionFile(), scene::toJson (controller->captureScene())); }
    void saveStudio()
    {
        write (studioFile(), studio::toJson (studio->project()));
        savedRevision = studio->revision();
    }
    void saveDj() { write (djFile(), dj->toJson()); }
    void timerCallback() override
    {
        if (stopRequested != 0)
            return quit();
        // Le travail du studio est mis à l'abri dans les secondes qui suivent.
        if (sinceLastSave % 5000 == 0 && studio->revision() != savedRevision)
            saveStudio();
        if ((sinceLastSave += kTickMs) >= 60000)
        {
            sinceLastSave = 0;
            saveSession();
            saveDj();
        }
    }

    void offerPluginsAfterCrash()
    {
        const auto hasPlugin = [this]
        {
            for (const auto id : allRacks())
                for (const auto& s : controller->rackState (id).slots)
                    if (s.kind == SlotState::Kind::plugin)
                        return true;
            return false;
        };
        if (! hasPlugin())
            return host->setLoadingEnabled (true);
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::WarningIcon)
                                          .withTitle (ui::utf8 ("La dernière session s'est arrêtée brutalement"))
                                          .withMessage (ui::utf8 ("Vos réglages sont revenus, mais les plugins n'ont pas été rechargés au cas où l'un d'eux serait en cause.\n\n"
                                                                  "Vous pourrez aussi les recharger plus tard depuis Réglages."))
                                          .withButton ("Recharger les plugins", 1)
                                          .withButton ("Continuer sans", 0),
                                      [this] (int result)
                                      {
                                          if (view != nullptr && result == 1)
                                              view->reloadPlugins();
                                      });
    }

    static constexpr int kTickMs = 250;
    int sinceLastSave = 0;
    juce::File folder;
    AppSettings settings;
    std::unique_ptr<IAudioRouterBackend> backend;
    std::unique_ptr<PluginHost> host;
    PluginWindows pluginWindows;
    DjEngine djEngine; // détruits après la console, dont l'audio les appelle
    StudioEngine studioEngine;
    std::uint32_t savedRevision = 0;
    std::unique_ptr<ConsoleController> controller;
    std::unique_ptr<MediaPool> media;
    std::unique_ptr<DjController> dj;
    std::unique_ptr<StudioController> studio;
    std::unique_ptr<HeadphoneLibrary> headphones;
    std::unique_ptr<ui::MainView> view;
    std::unique_ptr<Window> window;
};
} // namespace c1202

START_JUCE_APPLICATION (c1202::Application)
