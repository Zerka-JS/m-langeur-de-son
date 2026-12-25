# Plan de tests

## 1. Tests automatiques

`ctest` les lance tous ; la CI (`.github/workflows/build.yml`) fait de même sous Windows et Linux à
chaque envoi.

| Suite | Vérifie | Windows | Linux |
|---|---|:-:|:-:|
| `unit.scene` | aller-retour JSON exact, fichiers abîmés ou incomplets, valeurs hors plage, accents | ✓ | ✓ |
| `unit.dsp` | loi de fader réversible, courbes d'égaliseur, 16 programmes bornés et sans clic | ✓ | ✓ |
| `unit.eq` | profils AutoEq, Equalizer APO et REW, refus expliqués, son conforme à la courbe, fondu sans clic, sortie seule corrigée ; recherche, liste gardée, hors ligne, avec un **faux réseau** | ✓ | ✓ |
| `unit.rack` | série, parallèle, dry/wet, bypass, PDC à l'échantillon près, NaN, surcharge, modification pendant l'audio | ✓ | ✓ |
| `unit.mix` | matrice, gains, mute, solo du moteur Linux | ✓ | ✓ |
| `unit.engine` | gain, PAD, PAN, AUX pré/post, insert post-fader, insert USB, retours FX et leurs sorties, PFL, LINE/USB, changement de fréquence | ✓ | ✓ |
| `unit.voicemeeter` | connexion, Banana et Potato, synchronisation, inserts audio, voies internes, délais et tampons, cartes et pilotes, reconnexion — avec un **faux Voicemeeter** | ✓ | ✓ |
| `unit.controller` | qui fait foi à la connexion, platine jouée à travers un faux Banana jusqu'à A1, retour de la voix et retard au minimum, scènes hors ligne, racks, effet déplacé d'une colonne à l'autre, plugins absents, puis chargés en fin d'analyse | ✓ | ✓ |
| `unit.media` | lecture à vitesse variable, tempo détecté à 0,03 % près, WAV écrits et relus, fichier interrompu | ✓ | ✓ |
| `unit.dj` | calage de la synchro, boucles, repères, CUE, scratch, égaliseur, crossfader, casque, enregistrement | ✓ | ✓ |
| `unit.studio` | édition et annulation, fichiers de projet, lecture exacte, fondus, automation, prises recalées, export | ✓ | ✓ |
| `integration.PipeWire` | vrai serveur : son joué dans VAIO, capté sur B1 et A1, serveur tué puis relancé, nettoyage ; platine et piste du studio captées aux haut-parleurs, prise enregistrée, COUPER TOUT | | ✓ |
| `integration.JACK` | vrai serveur `jackd`, repli et reconnexion | | ✓ |
| `integration.PluginHost` | vrai plugin VST3, plugin qui plante, plugin figé, état, latence, fenêtre ; fichiers WAV, AIFF, FLAC, OGG, MP3 et fichiers abîmés ; téléchargement depuis un serveur local, qui se coupe, se tait ou déborde | ✓ | ✓ |

Les tests PipeWire et JACK lancent leur propre serveur, isolé : votre session audio n'est pas touchée.

L'installation Linux du [guide](GUIDE.md) est essayée ligne par ligne sur Ubuntu, Debian, Fedora, Arch et openSUSE neufs, jusqu'à
l'ouverture de la fenêtre (`.github/workflows/guide.yml`).

La vraie base AutoEq demande Internet : la CI l'essaie à part, sans bloquer.

```bash
./build/tests/mixeur2027_host_tests --no-skip "--test-case=*AutoEq*"
```

Recherche d'erreurs mémoire et d'accès concurrents (Linux) :

```bash
cmake -S . -B build-tsan -G Ninja -DMIXEUR2027_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_CXX_FLAGS="-fsanitize=thread" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan && ctest --test-dir build-tsan --output-on-failure
# même chose avec -fsanitize=address,undefined
```

## 2. Windows, avec un vrai Voicemeeter

**À faire avant toute diffusion**, avec Banana puis avec Potato : ces points n'ont été vérifiés qu'avec le
faux Voicemeeter.

| # | Action | Résultat attendu |
|---|---|---|
| W1 | Lancer sans Voicemeeter installé | l'assistant propose la page officielle ; aucun plantage |
| W2 | Installer Banana ou Potato, redémarrer, lancer la console | un bouton « Démarrer » par édition installée, puis connexion |
| W3 | Lancer avec Voicemeeter Standard ouvert | « mauvaise édition », en clair |
| W4 | Bouger les faders de Voicemeeter, puis ceux de la console | l'autre suit, sans à-coup ni retour en arrière |
| W5 | Jouer de la musique vers « Voicemeeter Input » | voie 7/8 active, égaliseur audible |
| W6 | Ajouter une réverbération en insert, puis sur FX 1 | audible ; latence affichée ; pas de craquement |
| W7 | Fermer Voicemeeter, attendre 10 s, le rouvrir | perte signalée, reconnexion seule, réglages de Voicemeeter conservés |
| W8 | Changer la taille de bloc et la fréquence dans Voicemeeter | l'audio reprend en moins d'une seconde |
| W9 | Laisser une autre application prendre les inserts | son nom apparaît ; reprise dès qu'elle les rend |
| W10 | Fenêtre d'activation de Voicemeeter affichée | la console attend ou signale, et **n'interagit pas** avec elle |
| W11 | Débrancher puis rebrancher la carte son A1 | l'audio reprend sans relancer la console |
| W12 | Banana : jouer une platine dans la voie 9/10, puis 4, puis USB | on l'entend en A1 chaque fois ; fader et MUTE de la voie agissent |
| W13 | Éteindre A1 sur la voie de la platine qui joue | bandeau rouge avec la raison ; il part quand on rallume A1 |
| W14 | Mettre 500 ms à A1 dans System Settings, puis SUPPRIMER LES DÉLAIS | le retard s'affiche en rouge, puis disparaît, à l'oreille aussi ; System Settings montre 0 |
| W15 | RAPIDE, puis SÛR | brève coupure, bloc de la barre d'état à 128 puis 512 ; mêmes valeurs dans System Settings |
| W16 | Banana : SOLO sur la voie USB pendant qu'un micro est ouvert | seul le retour USB s'entend |
| W17 | Carte et micro en MME, s'écouter au casque sur A1, puis RETARD AU MINIMUM | cartes en WDM dans Voicemeeter, tampons à 128, « swift » actif ; la voix revient nettement plus tôt, les millisecondes baissent |
| W18 | Même chose avec une carte ASIO sur A1 | la carte reste en ASIO ; son tampon se règle dans son pilote |
| W19 | EQ sur A2, chercher son casque, l'appliquer, comparer | différence audible sur A2 seulement ; ni clic ni retard ; profil retrouvé au lancement suivant |

## 3. Linux

| # | Action | Résultat attendu |
|---|---|---|
| L1 | Ubuntu, Fedora et Arch, sessions X11 et Wayland | la console s'ouvre, le son passe |
| L2 | Réglages du son du système | trois sorties et trois micros « Mixeur 2027 » |
| L3 | Choisir « Mixeur 2027 - Sortie B1 » comme micro dans Discord ou OBS | le mixage y arrive |
| L4 | `systemctl --user restart pipewire` pendant la lecture | reconnexion seule |
| L5 | Brancher et débrancher une carte USB affectée à A1 | la liaison revient avec elle |
| L6 | `PIPEWIRE_LATENCY=128/48000` | bloc de 128 affiché ; peu ou pas de décrochages |
| L7 | Quitter | plus aucun périphérique « Mixeur 2027 » |
| L8 | JACK seul, sans PipeWire | connexion, et avertissement sur les entrées virtuelles |

## 4. Plugins

À essayer sur chaque OS avec cinq plugins au moins : un gratuit simple, un à forte latence (limiteur
à anticipation), un à grande interface OpenGL, un protégé par un gestionnaire de licence, un ancien.

| # | Action | Résultat attendu |
|---|---|---|
| P1 | Analyse complète | chaque plugin apparaît, ou figure parmi les bloqués avec une raison |
| P2 | Ouvrir, redimensionner, fermer l'interface ; retirer le plugin fenêtre ouverte | aucun plantage |
| P3 | Régler, enregistrer la scène, relancer, rouvrir | réglages identiques |
| P4 | Ouvrir cette scène sur l'autre OS | plugins présents retrouvés ; absents signalés, état gardé |
| P5 | Plugin à forte latence sur une seule voie, même source sur deux voies | aucun effet de peigne |
| P6 | Tuer l'application pendant l'utilisation, relancer | la session revient sans plugins et propose de les recharger |
| P7 | Glisser un plugin d'une colonne à l'autre, fenêtre ouverte, pendant la lecture ; puis avec Ctrl | il suit avec ses réglages ; la copie est indépendante ; pas de coupure |
| P8 | Supprimer `plugins.xml` du dossier de réglages, relancer avec une session contenant un plugin | rouge pendant l'analyse, puis vert sans intervention |

## 5. Studio et platines, avec une vraie carte son

| # | Action | Résultat attendu |
|---|---|---|
| S1 | Enregistrer sa voix sur une piste pendant que d'autres jouent, puis tout réécouter | la voix tombe en place ; sinon, noter l'écart et le pilote |
| S2 | Enregistrer 30 minutes sur quatre pistes | aucune coupure ; fichiers complets |
| S3 | Tuer l'application pendant une prise, relancer | le WAV de la prise est lisible, le projet revient |
| S4 | Exporter, puis ouvrir le WAV ailleurs | même mixage, sans saturation |
| D1 | Charger vingt morceaux variés, comparer le tempo à une valeur connue | exact, ou corrigé par ×2 ou ÷2 |
| D2 | Mixer deux morceaux avec SYNC pendant cinq minutes | les temps restent ensemble |
| D3 | Écouter la platine B au casque pendant que A joue en salle | B ne sort que dans le casque |
| D4 | Passer d'une vue à l'autre pendant la lecture | aucune coupure |
| U1 | COUPER TOUT (F12) dans chaque vue, puis de nouveau | silence immédiat sur toutes les sorties ; tout revient comme avant |

## 6. Fidélité à la console

Avec la console ou son manuel sous les yeux : ordre des 16 effets, valeur du PAD, seuils et nombre
des LED, teintes des potards, sérigraphie. Corriger `src/core/model/ConsoleSpec.h` et `src/ui/Theme.h`.

## 7. Endurance et performance

- Huit heures de lecture avec huit plugins : décrochages, mémoire et CPU stables.
- Bloc de 128 à 48 kHz : CPU de la barre d'état sous 50 %, aucun slot coupé pour surcharge.
