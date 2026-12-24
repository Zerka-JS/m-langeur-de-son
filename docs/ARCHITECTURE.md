# Architecture

## Vue d'ensemble

```
┌──────────────────────────── UI JUCE (src/ui) ────────────────────────────┐
│ MainView : ChannelStrip ×8 · MasterSection · RackView · DiagnosticPanel  │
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
  ▼
gain et mute du bus → carte son (A1..A5) ou micro virtuel (B1..B3)
```

\* Le fader est appliqué par le moteur, après nous. Pour l'insert post-fader, on multiplie par le
gain du fader avant le plugin et on divise après : le plugin voit le bon niveau, la sortie est
exacte, et un fader au plancher donne du silence sans division par zéro.

Les effets sont calculés dans le bloc en cours : la console n'ajoute **aucun bloc de latence**.
Seule reste la latence propre aux plugins, compensée (voir plus bas).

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
| Reconnexion | automatique, `Login` unique par processus | automatique, graphe entièrement recréé |

La correspondance est la même partout :

| Console | Strip | Sous Potato | Sous Banana | Sous PipeWire |
|---|---|---|---|---|
| Voies 1 à 3 | 1 à 3 | Hardware Input 1-3 | Hardware Input 1-3 | entrées choisies dans Réglages |
| Voies 4 et 5 | 4 et 5 | Hardware Input 4-5 | absents | idem |
| Voie 6 | aucun | à affecter (clic sur l'entrée de la voie) | idem | idem |
| Voie 7/8 | 6 | Voicemeeter Input (VAIO) | Voicemeeter Input (VAIO) | « Mixeur 2027 - Entrée virtuelle (VAIO) » |
| Voie 9/10 | 7 | Voicemeeter AUX Input | Voicemeeter AUX Input | « Mixeur 2027 - Entrée AUX » |
| Retour USB / 2-TRACK | 8 | VAIO3 | absent | « Mixeur 2027 - Entrée VAIO3 / USB » |

L MIX R = A1, PHONES/CTRL ROOM = A2, AUX SEND = A3, USB OUT = B1 : ces quatre bus existent dans les
deux éditions. Ces rôles se changent dans le mixeur, en cliquant sur le nom d'un bus.

### Voicemeeter Banana et Potato

- La console raisonne toujours en 8 strips et 8 bus : une scène est la même partout.
  `RouterStatus::layout` dit ce que l'édition connectée offre. Le reste est grisé, n'est ni lu ni
  écrit, et garde ses réglages dans la scène.
- `VBVMR_GetVoicemeeterType` donne l'édition : 2 (Banana) ou 3 (Potato). Voicemeeter Standard est
  refusé, et l'assistant l'explique. Passer d'une édition à l'autre ne demande pas de relancer la console.
- Les numéros diffèrent : `Strip[3]` et `Bus[3]` sont VAIO et B1 sous Banana, l'entrée 4 et A4 sous
  Potato. Seule la table `Edition` de `VoicemeeterBackend.cpp` les connaît, canaux audio compris.
- `Login` au démarrage, `Logout` à la fermeture, une fois chacun.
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
2. **Cache** : `plugins.xml` garde les métadonnées ; un fichier inchangé n'est jamais rouvert.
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
| `settings.json` | périphériques, dossiers de plugins, disposition | non |
| `plugins.xml` | catalogue et liste noire | non |

Les trois derniers sont dans `%APPDATA%\Mixeur2027` ou `~/.config/Mixeur2027`.

L'application s'est d'abord appelée « Console 1202 ». Au premier lancement, elle copie les réglages de
l'ancien dossier `Console1202`. Le format de scène garde son identifiant `console1202.scene`, et le code
son espace de noms `c1202` : les scènes déjà enregistrées s'ouvrent toujours.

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
│   │   ├── dsp/              ConsoleEngine, MultiFx (16 programmes), filtres
│   │   ├── rack/             IRackEffect, RackSlot, Rack
│   │   └── util/             loi de fader, échanges sans verrou
│   ├── routing/              IAudioRouterBackend, RouterMixEngine, moteur simulé
│   │   ├── voicemeeter/      backend Windows
│   │   └── linux/            backend PipeWire / JACK
│   ├── control/              ConsoleController, réglages de la machine
│   ├── host/                 catalogue, analyse et chargement VST, fenêtres
│   ├── ui/                   composants
│   └── app/                  point d'entrée
├── tests/
│   ├── unit/                 cœur, contrôleur, faux Voicemeeter
│   ├── integration/          vrais PipeWire et JACK, vrai plugin VST3
│   └── plugins/              plugins de test (bon, planteur, figé)
└── docs/
```
