# Compromis techniques

## Licence de JUCE

JUCE 9 est sous double licence : **AGPLv3** ou commerciale. Distribuer l'application gratuitement
sous AGPLv3 oblige à publier tout le code sous cette licence. Pour la garder fermée, il faut une
licence JUCE commerciale. Le dépôt ne contient pas encore de fichier `LICENSE` : ce choix vous revient.

## VST2

Steinberg ne délivre plus de licence VST2 depuis 2018 et son SDK ne peut pas être redistribué. Le
dépôt ne le contient donc pas, et n'indique pas où le trouver.

- Sans SDK : VST3 seul. L'application le dit dans Réglages, et une scène contenant un VST2 reste lisible.
- Avec un SDK obtenu sous une licence encore valable : `-DCONSOLE1202_VST2_SDK_DIR=<dossier>`.

Le code VST2 passe par JUCE, comme le VST3, mais **il n'a pas été compilé ni testé** faute de SDK.

## Interfaces de plugins sous Linux : X11 ou Wayland

Les plugins VST Linux dessinent dans une fenêtre X11 que l'hôte leur fournit. JUCE utilise lui aussi X11.

- Session X11 : fonctionnement natif.
- Session Wayland : l'application passe par **XWayland**, présent par défaut sur les grandes
  distributions. À l'échelle fractionnaire, l'image peut être légèrement floue.
- Session Wayland sans XWayland : l'application ne s'ouvre pas.

## Taille de bloc et latence

| | Qui la fixe | Où la changer |
|---|---|---|
| Windows | le pilote de la sortie A1 de Voicemeeter | Menu > System Settings de Voicemeeter |
| Linux | PipeWire ; l'application demande 512 échantillons | `PIPEWIRE_LATENCY=128/48000 Console1202` |

À 48 kHz, un bloc de 512 dure 10,7 ms, un bloc de 128, 2,7 ms. Plus il est court, moins un plugin a
de temps pour calculer. La console n'ajoute aucun bloc ; la barre d'état affiche la latence des effets.

Au-delà de 16 384 échantillons de latence pour un slot, la compensation s'arrête.

## Limites de l'API Voicemeeter

- Banana n'a ni les entrées 4, 5 et VAIO 3, ni les bus A4, A5 et B3. Cinq colonnes au plus reçoivent
  donc du son ; une colonne grisée revient en lui choisissant une autre entrée.
- Les inserts audio ne servent qu'une application à la fois.
- Les entrées virtuelles ont 8 canaux : les effets traitent les deux premiers, les autres passent intacts.
- Fader, mute et solo restent dans Voicemeeter : un mute coupe donc aussi la queue de réverbération
  placée en insert, mais pas celle des bus FX.
- L'état de la licence n'est pas exposé (voir ARCHITECTURE.md).

## Écarts avec la console d'origine

- **Ajouts** : le mixeur en colonnes, MUTE et SOLO par voie, FX 2 à 4, inserts, matrice A1–B3. Seuls
  MUTE, SOLO et INS apparaissent dans la vue « Console fidèle ».
- **GAIN** : −10 à +34 dB, la course « ligne ». La préamplification micro reste celle de la carte son.
- **+48 V** : simple témoin. Aucune interface logicielle standard ne commande l'alimentation fantôme.
- **À confirmer** sur la console ou son manuel complet : valeur du PAD, seuils des LED, ordre des 16
  effets, largeur de la bande MID, teintes exactes. Tout est dans `ConsoleSpec.h` et `Theme.h`.
- Les algorithmes des 16 effets sont originaux : même famille que ceux de la console, pas une copie de son DSP.
