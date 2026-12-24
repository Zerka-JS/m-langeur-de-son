# Spécification de l'interface

## Gestes communs à tous les potards et faders

| Geste | Effet |
|---|---|
| Glisser verticalement | régler ; la valeur s'affiche à côté |
| Maj + glisser | réglage fin |
| Double-clic, ou Suppr | valeur d'origine |
| Clic droit, ou Entrée | saisie au clavier (virgule ou point) |
| Molette, flèches | pas à pas ; Maj pour des pas cinq fois plus fins |

Attraper le capuchon d'un fader ne le fait jamais sauter. Une valeur changée ailleurs (Voicemeeter,
scène) déplace la commande, sauf pendant qu'on la tient.

## Deux vues

| | Mixeur (par défaut) | Console fidèle |
|---|---|---|
| Contenu | tout, une colonne par source et par bus | les commandes de la console d'origine |
| Effets | dans chaque colonne | par INS, RACK FX et INS MASTER |
| Taille | s'étire avec la fenêtre | 892 × 720, mise à l'échelle sans changer les proportions |

« Rack détaillé » ajoute à l'une ou l'autre le panneau `RackView`, ancré à droite (380 px) ou dans
sa propre fenêtre.

## Le mixeur

Même principe que la table de mixage de REAPER : tout ce qui a un fader a sa colonne, avec sa liste
d'effets en haut et son nom en bas.

    8 voies │ USB / 2-TRACK │ FX 1-4 ║ L MIX R │ SORTIES A1..B3

Les sections sont à la même hauteur dans toutes les colonnes, pour se lire en ligne :

| Section | Voie | USB | FX 1–4 | L MIX R |
|---|---|---|---|---|
| Entrée | choix de l'entrée, canal si mono | choix de l'entrée | – | choix du bus de sortie |
| **Effets** | avant et après le fader | avant le fader | le rack du bus | insert master |
| Départs | AUX et PRE, FX 1–4 | – | retour vers AUX | AUX SEND, casque |
| Tonalité | GAIN, PAD, 80 Hz ou USB, égaliseur | – | SEND, PARAM | +48 V, POWER |
| Sorties | A1–B3 | A1–B3 | A1–B3 | SANS EFFETS (bypass global) |
| | PAN, MUTE, SOLO, PFL, PEAK | MUTE | MUTE | MUTE |
| Fader | niveau et afficheur | idem | retour vers le mixage | sortie principale |

- **Choix d'une entrée** déjà prise par une autre colonne : les deux colonnes échangent leurs entrées.
- **Voicemeeter Banana** : les colonnes dont l'entrée n'existe pas sont estompées et leur entrée passe
  en jaune ; les boutons et les niveaux de A4, A5 et B3 sont désactivés.
- **Largeur** : 88 à 150 px par colonne, selon la fenêtre. En dessous, les voies défilent ; L MIX R
  et SORTIES restent visibles.
- **Hauteur** : la place libre va pour 45 % aux effets, le reste au fader. La vue est réduite sous
  660 px de haut et agrandie au-delà de 1500 × 800.
- **Afficheur** : à la même échelle que le fader, après fader. Vert, jaune dès −12 dB, rouge dès −3 dB.
- La valeur sous le fader se clique pour être saisie ; le nom d'une voie se double-clique pour être changé.

### Liste d'effets

| Geste | Effet |
|---|---|
| « + VST » | choisir un plugin ou un effet interne ; on tape pour chercher, Entrée pour ajouter |
| Clic, ou Entrée | ouvrir la fenêtre du plugin, ou choisir le programme d'un effet interne |
| Clic sur la pastille, ou Espace | activer, contourner |
| Glisser | changer l'ordre ou la colonne ; Ctrl pour copier. Le son des autres effets ne s'interrompt pas |
| Clic droit | dry/wet, parallèle, avant ou après le fader, réglages détaillés, retirer |
| Suppr | retirer |

Pastille verte : actif. Noire : contourné. Ligne rouge : plugin absent ou en défaut, la raison est
dans l'infobulle. Trait bleu sous le nom : dosage dry/wet. Trait bleu à gauche : en parallèle.

## Composants

### `Knob`
Course de 288°, onze graduations, repère blanc. Couleur du capuchon selon la section : gris clair
GAIN, bleu EQ, ambre AUX, rouge FX, gris PAN. Taille 41 px sur une tranche, jusqu'à 60 px au master.

### `Fader`
Course −∞ (−60 dB) à +12 dB, 0 dB à 76 % de la hauteur, 10 dB entre −10 et −20 sur 15 % de course.
La loi (`FaderTaper.h`) est exactement réversible, pour rester synchrone avec Voicemeeter.
Capuchon gris sur les voies, rouge sur L MIX R.

### `LedMeter`
12 LED : 7 vertes, 3 jaunes, 2 rouges. Montée immédiate, retombée de 20 dB/s, crête tenue 1 s.
Tranche : 1 colonne, avant fader. Master et bus : 2 colonnes, après traitement. Le mixeur utilise
`BarMeter`, continu, avec les mêmes temps.

### `ChannelStrip`, de haut en bas
Nom (menu : renommer, choisir l'entrée, source mono) · PAD et 80 Hz, ou USB en stéréo · GAIN · HIGH ·
MID (mono seulement) · LOW · AUX et PRE · FX · PAN ou BAL · MUTE, SOLO · PFL, INS · PEAK · fader et afficheur.
Le nom d'une voie sans entrée, ou dont l'entrée n'existe pas dans Banana, est grisé.

### `MasterSection`
- DIGITAL EFFECTS : afficheur, sélecteur 1–16 à crans, PARAMETER, ON, SIGNAL, accès au rack.
- SENDS / RETURNS : AUX SEND, FX SEND, retours vers AUX et vers MIX.
- USB / 2-TRACK IN, PHONES / CTRL ROOM, +48 V, POWER (allumé quand l'audio tourne), L MIX R.

Le sélecteur pilote l'effet interne du bus FX 1. S'il a été remplacé par des plugins, l'afficheur
montre « RACK VST » et les deux potards sont grisés.

### `RackView` et ses slots
- En-tête : choix de la chaîne, bypass global, détacher. Bus FX : SEND, TO MIX, TO AUX, ON.
- Slot : ON (bypass), nom (ouvre l'interface du plugin, ou le choix du programme), `//` (parallèle),
  monter, descendre, retirer, WET, PARAM pour un effet interne, CPU et latence.
- Slot en défaut : fond rouge et explication. ON réessaie ; « Réessayer » recharge un plugin absent.
- Un slot parallèle est décalé et relié au précédent par un trait bleu.

### `DiagnosticPanel`
Couvre la console tant que le moteur audio n'est pas connecté : une ligne par contrôle, un bouton
quand une action peut réparer. Il disparaît à la connexion. Un clic sur la barre d'état le rouvre.

### Barre d'état
Pastille (vert : actif, jaune : connecté sans audio, rouge : absent), moteur et version, fréquence,
bloc, latence des effets, CPU, décrochages, et mention sur la licence Voicemeeter si la place le permet.

## Raccourcis

Ctrl+N nouvelle scène · Ctrl+O ouvrir · Ctrl+S enregistrer · Ctrl+Maj+S enregistrer sous · Tab passer
d'une commande à l'autre.

## Accessibilité

Chaque commande a un nom lu par les lecteurs d'écran (« Voie 1 · HIGH 12 kHz ») et se règle
entièrement au clavier. Le focus est entouré de bleu.
