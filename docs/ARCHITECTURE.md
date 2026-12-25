# Architecture

## Vue d'ensemble

```
┌──────────────────────────── UI JUCE (src/ui) ────────────────────────────┐
│ MainView : MixerView · ConsoleSurface · StudioView · DjView · SideMixer  │
└───────────────┬──────────────────────────────────────────┬───────────────┘
                │ edit() / pump() ~30 Hz                   │ fenêtres natives
┌───────────────▼───────────────┐            ┌─────────────▼───────────────┐
│ ConsoleController (src/control)│◄──────────►│ PluginHost (src/host)       │
│ état, scènes, synchronisation  │ IPluginLoader │ catalogue, analyse isolée │
└───────┬───────────────┬────────┘            └─────────────────────────────┘
        │ réglages      │ réglages, niveaux
┌───────▼────────┐  ┌───▼──────────────────── IAudioRouterBackend ─────────┐
│ ConsoleEngine  │◄─┤ VoicemeeterBackend │ PipeWireJackBackend │ Simulated  │
│ DSP + racks    │  │ (Windows)          │ (Linux)             │ (tests)    │
└────────────────┘  └──────────────────────────────────────────────────────┘
      ▲  processStrips() / processBuses(), thread audio du moteur
```

Une seule règle de dépendance : `src/core`, `src/routing` et `src/control` ignorent JUCE. Ils se
compilent et se testent seuls, et l'UI ne connaît ni Voicemeeter ni PipeWire.

## Trajet du signal

Voicemeeter impose l'endroit où une application peut intervenir : avant chaque strip, puis avant
chaque bus. Le moteur Linux reprend exactement les deux mêmes points. Tout le reste du code est donc
identique sur les deux systèmes.

```
entrée du strip
  │  processStrips()
  ├─ GAIN, PAD, coupe-bas, égaliseur ─ insert PRÉ ─ PAN ─ insert POST* ─┐
  │                      └─ départs AUX, FX 1-4, PFL                    │
  ▼                                                                     ▼
fader, mute, solo, matrice A1..B3   ← Voicemeeter, ou RouterMixEngine sous Linux
  │  processBuses()
  ├─ + retours FX, + AUX, PFL à la place de l'écoute, insert MASTER
  ├─ captation par le studio et les platines
  ├─ correction du casque (sorties A)
  ▼
gain et mute du bus → carte son (A1..A5) ou micro virtuel (B1..B3)
```

\* Le fader est appliqué par le moteur, après nous. Pour l'insert post-fader, on multiplie par le
gain du fader avant le plugin et on divise après : le plugin voit le bon niveau, la sortie est
exacte, et un fader au plancher donne du silence sans division par zéro.

Les effets sont calculés dans le bloc en cours : la console n'ajoute **aucun bloc de latence**.
Seule reste la latence propre aux plugins, compensée (voir plus bas).

## Studio et platines : les invités de la console

`StudioEngine` et `DjEngine` sont des `IConsoleGuest`. À chaque bloc, le moteur les appelle avant ses
propres calculs et ils ajoutent leur son **à l'entrée des voies**, juste avant le GAIN :

```
StudioEngine ─┐                       ┌─ voie choisie (GAIN, EQ, VST, fader, sorties)
              ├─ IConsoleGuest::render ┤
DjEngine ─────┘                       └─ casque : platines en pré-écoute, dans le bus d'écoute
```

Tout le reste de la console s'applique donc sans code en plus : VST, départs, fader, mute, COUPER TOUT.
Par défaut, les platines arrivent dans la voie 9/10 et les pistes du studio dans le retour USB.

| Partie | Rôle | Thread |
|---|---|---|
| `StudioProject` | pistes, clips, automation : de simples valeurs. Annuler remet une copie | messages |
| `StudioController` | édition, annulation, transport, prises, imports, export | messages |
| `StudioEngine` | lecture des clips, fondus, automation, métronome, capture des prises | audio |
| `DjController` | platines, tempo, synchro, boucles, repères, bibliothèque | messages |
| `DjEngine` | lecture à vitesse variable, scratch, égaliseur, filtre, effet, crossfader | audio |
| `MediaPool` | décodage et analyse (forme d'onde, tempo, niveau), une seule fois par fichier | son propre thread |
| `DiskRecorder` | écriture des WAV par une file sans verrou | son propre thread |

- **Les fichiers sont lus en entier en mémoire** : l'audio ne touche jamais au disque, et le scratch ou
  un saut de boucle sont immédiats.
- **Vitesse variable** : sinus cardinal fenêtré sur 16 points (`SincReader`). À vitesse d'origine et
  fréquence égale, les échantillons sortent intacts.
- **Prises** : elles sont recalées de la latence annoncée par le moteur et les effets, et le WAV reste
  lisible même après un arrêt brutal.
- **COUPER TOUT** (`ConsoleController::setPanic`) coupe les huit bus et retient leur état. La lecture
  et l'enregistrement continuent ; un second appui remet chaque sortie comme avant.

## Threads

| Thread | Rôle | Interdits |
|---|---|---|
| Messages (UI) | état, plugins, `pump()` | attendre l'audio |
| Audio (Voicemeeter, PipeWire ou JACK) | `ConsoleEngine`, `RouterMixEngine` | verrou, allocation, appel système |
| Moteur de routage | connexion, reconnexion, `IsParametersDirty` | toucher à l'UI |
| Analyse des plugins | lance un processus par fichier | charger un plugin lui-même |

Entre UI et audio, deux mécanismes sans verrou :

- `TripleBuffer<T>` pour les réglages : l'audio lit toujours la version la plus récente ;
- `RealtimeSwap<T>` pour la structure des racks : la nouvelle chaîne est construite et préparée à
  part, puis échangée. L'ancienne est détruite sur le thread de messages.

Quand la fréquence ou la taille de bloc change, l'audio passe sans effet jusqu'à ce que
`ConsoleEngine::service()` ait tout préparé sur le thread de messages.

## `IAudioRouterBackend`

| | `VoicemeeterBackend` | `PipeWireJackBackend` |
|---|---|---|
| Qui mixe | Voicemeeter Banana ou Potato | `RouterMixEngine`, dans notre nœud |
| Interface | API Remote officielle (`VoicemeeterRemote64.dll`) | libpipewire, sinon libjack |
| Périphériques virtuels | ceux de Voicemeeter | 3 sorties et 3 micros créés à la volée |
| Fait foi à la connexion | Voicemeeter (la console s'aligne) | la console |
| Délais et tampons (`EngineTiming`) | lus et réglés par l'API | aucun délai ; tampon fixé par le serveur |
| Reconnexion | automatique, `Login` unique par processus | automatique, graphe entièrement recréé |

La correspondance est la même partout :

| Console | Strip | Sous Potato | Sous Banana | Sous PipeWire |
|---|---|---|---|---|
| Voies 1 à 3 | 1 à 3 | Hardware Input 1-3 | idem | entrées choisies dans Réglages |
| Voies 4 et 5 | 4 et 5 | Hardware Input 4-5 | **interne** | idem |
| Voie 6 | aucun | à affecter (clic sur le nom de la voie) | idem | idem |
| Voie 7/8 | 6 | Voicemeeter Input (VAIO) | idem | « Mixeur 2027 - Entrée virtuelle (VAIO) » |
| Voie 9/10 | 7 | Voicemeeter AUX Input | idem | « Mixeur 2027 - Entrée AUX » |
| Retour USB / 2-TRACK | 8 | VAIO3 | **interne** | « Mixeur 2027 - Entrée VAIO3 / USB » |
| Bus | 1 à 8 | A1–A5, B1–B3 | A1–A3, B1, B2 | A1–A5, B1–B3 |

**Interne** : Banana n'a pas cette entrée, mais les platines et le studio peuvent y jouer (voir plus bas).

L MIX R = A1, PHONES/CTRL ROOM = A2, AUX SEND = A3, USB OUT = B1. Ces rôles se changent dans le
mixeur, en cliquant sur le nom d'un bus.

### Voicemeeter Banana et Potato

- `Login` au démarrage, `Logout` à la fermeture, une fois chacun.
- `VBVMR_GetVoicemeeterType` donne l'édition : 2 (Banana) ou 3 (Potato). Standard est refusé, faute de
  voies. `VoicemeeterLayout` dit où tombent, dans chacune, les voies, les bus et les canaux audio.
- **Ce que Banana n'a pas** : la console garde ses huit voies et ses huit bus. Les voies internes sont
  mélangées ici (`StripFader`), dans l'insert de sortie, avec leur fader, leur mute, leur solo et leurs
  routes. Ces réglages appartiennent à la console et ne sont jamais envoyés à Voicemeeter. Les bus absents
  sont grisés et ne mènent nulle part. `RouterStatus::layout` l'annonce au reste de l'application.
- **Délais** : `Option.delay` (délai de chaque sortie A), délai caché dans l'égaliseur des bus,
  `Option.buffer.*`, `Option.mode.exclusif` et `Option.mode.swift`, relus deux fois par seconde. Un tampon
  changé est suivi d'un seul `Command.Restart` ; un délai se change sans couper le son.
- **Cartes et pilotes** (`EngineDevices`) : l'API donne le nom de la carte de chaque entrée et sortie, pas son
  pilote. Il est déduit de la liste des périphériques (les noms MME sont coupés à 31 caractères), de ce que la
  console a choisi elle-même et, pour A1, de la taille des blocs. Dans le doute, il reste inconnu.
- **Retour de la voix** (`ConsoleController::voiceDelay`) : délai de la sortie, tampon du micro le plus lent,
  tampon de la sortie et latence des effets.
- Les réglages sont lus et écrits par l'API. Une valeur que l'utilisateur vient de changer n'est pas
  écrasée par une lecture en retard : le fader ne « rebondit » pas.
- L'audio passe par les inserts officiels (`VBVMR_AudioCallbackRegister`, entrées et sorties). Une
  seule application peut les tenir : si elle est déjà là, l'assistant la nomme.
- L'API ne dit pas si Voicemeeter est enregistré. L'application l'indique et ne cherche pas à le
  deviner. **Aucun code ne touche à la licence, au délai d'activation ou au donationware.**

### PipeWire et JACK

- Un seul nœud (`pw_filter`) porte les 16 entrées et 16 sorties : un seul cycle de traitement.
- Les entrées et micros virtuels n'existent que pendant l'exécution : rien n'est écrit dans la
  configuration du système.
- Les liaisons sont recréées quand un périphérique apparaît ou disparaît. Un appareil choisi puis
  débranché est repris à son retour.
- Au démarrage sans serveur, l'application demande à systemd de lancer `pipewire`, `pipewire-pulse`
  et `wireplumber`.
- JACK seul fonctionne, mais sans entrées virtuelles visibles par les applications de bureau.

## Correction du casque

`HeadphoneLibrary` garde la liste d'AutoEq (8 800 mesures) une semaine sur le disque, et s'en sert plus
longtemps sans réseau. Elle travaille sur son propre thread ; `WebFetcher` télécharge, avec WinINet sous
Windows et libcurl sous Linux. `parseEqText` lit un profil, au plus 32 filtres, et refuse ce qu'il ne saurait pas
rendre fidèlement. `ParametricEq` l'applique en double précision, sans latence, avec un fondu de 20 ms à chaque
changement.

Le profil dépend du casque branché : il est dans les réglages de la machine (`AppSettings`), pas dans la scène.

## Racks et latence

Un rack est une suite d'étages en série. Un étage peut contenir plusieurs slots en parallèle, dont
la moyenne est prise. Chaque slot a son bypass, son dry/wet, sa mesure de CPU et sa protection :

- sortie non finie (NaN, infini) → slot isolé, signal d'origine conservé ;
- dépassement de CPU pendant une seconde → slot coupé.

Il y a un rack partout où passe du son (`RackId`) : avant et après le fader des huit voies, sur le
retour USB, sur les quatre bus d'effets et sur le master. Chaque bus d'effets a ses propres sorties
A1–B3. `ConsoleController::transferSlot` déplace un effet d'un rack à l'autre sans le recharger : le
plugin garde ses réglages, sa fenêtre et sa mémoire.

La compensation de latence (PDC) aligne, dans cet ordre : dry et wet d'un slot, branches parallèles
d'un étage, voies et retour USB entre eux, puis signal direct et retours d'effets. Elle se désactive dans Réglages.

## Hébergement VST

1. **Analyse** : l'application se relance avec `--scan-plugin` pour chaque fichier nouveau ou modifié.
   Un plugin qui plante ou ne répond pas en 30 s est mis en liste noire, avec sa raison.
2. **Cache** : `plugins.xml` garde les métadonnées ; un fichier inchangé n'est jamais rouvert. Une scène
   ouverte avant la fin de l'analyse reçoit ensuite les plugins qui lui manquaient, et eux seuls
   (`ConsoleController::loadMissingPlugins`).
3. **Chargement** : un témoin est écrit sur disque avant, effacé après. S'il est encore là au
   démarrage suivant, le plugin est bloqué.
4. **Reprise** : après un arrêt brutal, la session revient sans ses plugins et propose de les recharger.

Un plugin chargé partage la mémoire de l'application : s'il plante en cours de traitement, il
l'emporte. L'isoler demanderait un processus par plugin, avec au moins un bloc de latence en plus.

## Fichiers

| Fichier | Contenu | Portable |
|---|---|---|
| scène `*.json` | tous les réglages, racks et états de plugins | oui |
| `session.json` | dernière scène, enregistrée chaque minute et à la fermeture | oui |
| `settings.json` | périphériques, dossiers de plugins, vue affichée, projet ouvert | non |
| projet `*.c1202studio` | pistes, clips, automation. Les sons du même dossier y sont notés en relatif | oui, avec ses sons |
| `studio.json` | projet en cours, enregistré dans les secondes qui suivent une modification | non |
| `platines.json` | réglages des platines ; tempo, repères et CUE de chaque morceau connu | non |
| `plugins.xml` | catalogue et liste noire | non |

Sauf les scènes et les projets, tout est dans `%APPDATA%\Mixeur2027` ou `~/.config/Mixeur2027`. Les
prises et les sets enregistrés vont dans `Musique/Mixeur 2027`.

L'application s'est d'abord appelée « Console 1202 ». Au premier lancement, elle copie les réglages de
l'ancien dossier `Console1202`, et `Musique/Console 1202` sert toujours s'il existe déjà. Les formats gardent
leurs identifiants (`console1202.scene`, `console1202.studio`, `.c1202studio`) et le code son espace de noms
`c1202` : les scènes et les projets déjà enregistrés s'ouvrent toujours.

### Portabilité des scènes

Une scène ne contient ni nom de carte son ni chemin obligatoire. Un plugin est retrouvé par son
identifiant VST3, commun aux deux systèmes, puis par son nom et son fabricant. S'il manque, son slot
reste en place avec son état : la scène peut être réenregistrée sans rien perdre.

```json
{
  "format": "console1202.scene",
  "version": 1,
  "name": "Concert",
  "channels": [
    { "name": "Chant", "strip": 1, "gainDb": 6.0, "eq": { "highDb": 2.0, "midDb": 0.0, "lowDb": -3.0 },
      "fxDb": [-12.0, -80.0, -80.0, -80.0], "faderDb": -4.5, "routes": ["A1", "B1"],
      "insertPre": { "bypass": false, "slots": [
        { "type": "plugin", "wet": 1.0, "bypass": false, "parallel": false, "state": "VkMy...",
          "plugin": { "format": "VST3", "uid": "c5d0998b", "name": "...", "manufacturer": "..." } } ] } }
  ]
}
```

La lecture tolère les champs inconnus, absents ou hors plage ; une version plus récente est refusée
avec une explication.

## Arborescence

```
├── CMakeLists.txt            options et bibliothèque du cœur
├── cmake/                    dépendances (JUCE, PipeWire, JSON, doctest), avertissements
├── src/
│   ├── core/
│   │   ├── model/            ConsoleSpec (console réelle), ConsoleState, SceneSerializer
│   │   ├── dsp/              ConsoleEngine et ses invités, MultiFx (16 programmes), filtres, correction du casque
│   │   ├── media/            sons en mémoire, analyse du tempo, écriture des WAV
│   │   ├── studio/           projet, moteur et export du studio
│   │   ├── dj/               moteur des platines
│   │   ├── rack/             IRackEffect, RackSlot, Rack
│   │   └── util/             loi de fader, échanges sans verrou
│   ├── routing/              IAudioRouterBackend, RouterMixEngine, StripFader, moteur simulé
│   │   ├── voicemeeter/      backend Windows, plan des éditions Banana et Potato
│   │   └── linux/            backend PipeWire / JACK
│   ├── control/              ConsoleController, StudioController, DjController, réglages, profils de casque
│   ├── host/                 catalogue, analyse et chargement VST, fenêtres, fichiers audio, téléchargement
│   ├── ui/                   composants
│   └── app/                  point d'entrée
├── tests/
│   ├── unit/                 cœur, contrôleur, faux Voicemeeter
│   ├── integration/          vrais PipeWire et JACK, vrai plugin VST3
│   └── plugins/              plugins de test (bon, planteur, figé)
└── docs/
```
