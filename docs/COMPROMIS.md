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
- **Debian 12** : son PipeWire n'annonce pas les décrochages. Le compteur, en bas à droite, reste donc à zéro.

## Taille de bloc et latence

| | Qui la fixe | Où la changer |
|---|---|---|
| Windows | le pilote de la sortie A1 de Voicemeeter | Réglages > Retour de la voix et délais, ou System Settings de Voicemeeter |
| Linux | PipeWire ; l'application demande 512 échantillons | `PIPEWIRE_LATENCY=128/48000 Console1202` |

À 48 kHz, un bloc de 512 dure 10,7 ms, un bloc de 128, 2,7 ms. Plus il est court, moins un plugin a
de temps pour calculer. La console n'ajoute aucun bloc.

**Le retour de la voix affiché est un minimum** : délai ajouté à la sortie, tampon du micro, tampon de la
sortie et latence des effets. En WDM partagé, Windows livre le micro au mieux toutes les 10 ms ; le mode
« swift » ou exclusif descend plus bas, au risque de craquements sur certaines cartes. La carte son, son pilote et un casque Bluetooth (souvent 100 à 250 ms) s'y ajoutent sans que rien
ne permette de les lire. Sont hors de portée aussi : « Écouter ce périphérique » de Windows, et le retour
audio d'OBS ou de Discord, qui font entendre le son une seconde fois.

Au-delà de 16 384 échantillons de latence pour un slot, la compensation s'arrête.

## Limites de l'API Voicemeeter

- Les inserts audio ne servent qu'une application à la fois.
- L'API donne le nom des cartes, pas leur pilote. La console ne l'affiche que s'il se déduit sans ambiguïté.
- **MME** ne descend pas sous 512 échantillons ici : c'est la valeur basse conseillée par VB-Audio.
- **Banana** : un solo posé sur une voie interne (4, 5 ou USB) tait les voies de Voicemeeter dans l'insert,
  sans toucher à leurs boutons ; sa fenêtre ne le montre donc pas. À l'inverse, un solo posé dans
  Voicemeeter tait bien les voies internes.
- Les entrées virtuelles ont 8 canaux : les effets traitent les deux premiers, les autres passent intacts.
- Fader, mute et solo restent dans Voicemeeter : un mute coupe donc aussi la queue de réverbération
  placée en insert, mais pas celle des bus FX.
- L'état de la licence n'est pas exposé (voir ARCHITECTURE.md).

## Correction du casque

- Elle vaut pour un modèle, pas pour votre exemplaire ni vos oreilles : c'est un point de départ.
- Le préampli du profil baisse le volume, souvent de 5 à 8 dB, pour ne jamais saturer.
- Les corrections différentes à gauche et à droite et les fichiers `GraphicEQ` sont refusés, avec une explication.
- Elle passe par l'insert de sortie de Voicemeeter : si une autre application le tient, elle ne s'entend pas.
- La recherche demande Internet la première fois. Sous Linux, elle demande aussi libcurl ; sans elle, reste l'import.

## Studio : ce qu'il ne fait pas

- **Ni MIDI, ni instruments virtuels, ni partition** : c'est un studio audio, pas un Cubase complet.
- **Changer le tempo du projet ne change pas la vitesse des clips** : seule la grille bouge.
- **Les VST sont ceux des voies de la console**, pas des pistes. L'export mélange les pistes avec leur
  volume, panoramique, égaliseur et automation, **sans** les effets de la console. Pour les garder,
  enregistrez L MIX R sur une piste.
- **Deux clips qui se chevauchent s'additionnent** ; « Fondu croisé » les raccorde.
- **Prises** : le recalage suit la latence annoncée par le système. Un pilote qui l'annonce mal laisse
  un décalage de quelques millisecondes, à corriger en glissant le clip sans magnétisme (Ctrl).
- **Métronome** : il passe par le retour USB, donc aussi dans les sorties cochées sur cette voie.

## Platines : ce qu'elles ne font pas

- **Le tempo change aussi la hauteur du son**, comme sur un vinyle : pas de « key lock ».
- **Tempo détecté** : fiable sur une musique à rythme régulier. Sinon, le menu BPM le corrige, et la
  correction est retenue. Un morceau dont le tempo varie ne peut pas rester calé.
- **Deux platines**, sans échantillonneur, vidéo, contrôleur MIDI ni service de streaming.
- **Pré-écoute** : il faut une sortie casque distincte, réglée comme bus d'écoute.

## Fichiers audio

- Lus partout : WAV, AIFF, FLAC, Ogg Vorbis et MP3. L'AAC (`.m4a`) et le WMA ne le sont que sous
  Windows, par ses propres décodeurs.
- Chargés entiers en mémoire : environ 23 Mo par minute de stéréo à 48 kHz, 3 Go au plus par fichier.

## Écarts avec la console d'origine

- **Ajouts** : le mixeur en colonnes, MUTE et SOLO par voie, FX 2 à 4, inserts, matrice A1–B3. Seuls
  MUTE, SOLO et INS apparaissent dans la vue « Console fidèle ».
- **GAIN** : −10 à +34 dB, la course « ligne ». La préamplification micro reste celle de la carte son.
- **+48 V** : simple témoin. Aucune interface logicielle standard ne commande l'alimentation fantôme.
- **À confirmer** sur la console ou son manuel complet : valeur du PAD, seuils des LED, ordre des 16
  effets, largeur de la bande MID, teintes exactes. Tout est dans `ConsoleSpec.h` et `Theme.h`.
- Les algorithmes des 16 effets sont originaux : même famille que ceux de la console, pas une copie de son DSP.
