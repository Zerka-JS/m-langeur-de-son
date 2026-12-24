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

## Deux dispositions

| | Console fidèle | Rack étendu |
|---|---|---|
| Taille logique | 892 × 720 | 1354 × 720, plus le rack (380 au minimum) |
| Contenu | les commandes de la console | + A1–B3, FX 2–4, colonne des bus, rack |
| Rack | masqué (INS ou RACK FX y conduit) | ancré à droite ou dans sa propre fenêtre |

La surface est dessinée à taille fixe puis mise à l'échelle : les proportions ne changent jamais.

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
Tranche : 1 colonne, avant fader. Master et bus : 2 colonnes, après traitement.

### `ChannelStrip`, de haut en bas
Nom (menu : renommer, choisir l'entrée, source mono) · PAD et 80 Hz, ou USB en stéréo · GAIN · HIGH ·
MID (mono seulement) · LOW · AUX et PRE · FX · PAN ou BAL · MUTE, SOLO · PFL, INS · PEAK · fader et afficheur.
Une voie sans entrée est grisée.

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
