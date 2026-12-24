# Plan de tests

## 1. Tests automatiques

`ctest` les lance tous ; la CI (`.github/workflows/build.yml`) fait de même sous Windows et Linux à
chaque envoi.

| Suite | Vérifie | Windows | Linux |
|---|---|:-:|:-:|
| `unit.scene` | aller-retour JSON exact, fichiers abîmés ou incomplets, valeurs hors plage, accents | ✓ | ✓ |
| `unit.dsp` | loi de fader réversible, courbes d'égaliseur, 16 programmes bornés et sans clic | ✓ | ✓ |
| `unit.rack` | série, parallèle, dry/wet, bypass, PDC à l'échantillon près, NaN, surcharge, modification pendant l'audio | ✓ | ✓ |
| `unit.mix` | matrice, gains, mute, solo du moteur Linux | ✓ | ✓ |
| `unit.engine` | gain, PAD, PAN, AUX pré/post, insert post-fader, insert USB, retours FX et leurs sorties, PFL, LINE/USB, changement de fréquence | ✓ | ✓ |
| `unit.voicemeeter` | connexion, Banana et Potato, passage de l'un à l'autre, synchronisation, inserts audio, reconnexion — avec un **faux Voicemeeter** | ✓ | ✓ |
| `unit.controller` | qui fait foi à la connexion, scènes hors ligne, scène Potato ouverte sous Banana, racks, effet déplacé d'une colonne à l'autre, plugins absents | ✓ | ✓ |
| `integration.PipeWire` | vrai serveur : son joué dans VAIO, capté sur B1 et A1, serveur tué puis relancé, nettoyage | | ✓ |
| `integration.JACK` | vrai serveur `jackd`, repli et reconnexion | | ✓ |
| `integration.PluginHost` | vrai plugin VST3, plugin qui plante, plugin figé, état, latence, fenêtre | ✓ | ✓ |

Les tests PipeWire et JACK lancent leur propre serveur, isolé : votre session audio n'est pas touchée.

Recherche d'erreurs mémoire et d'accès concurrents (Linux) :

```bash
cmake -S . -B build-tsan -G Ninja -DCONSOLE1202_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_CXX_FLAGS="-fsanitize=thread" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan && ctest --test-dir build-tsan --output-on-failure
# même chose avec -fsanitize=address,undefined
```

## 2. Windows, avec le vrai Voicemeeter

**À faire avant toute diffusion**, une fois avec Banana et une fois avec Potato : ces points n'ont été vérifiés qu'avec le faux Voicemeeter.

| # | Action | Résultat attendu |
|---|---|---|
| W1 | Lancer sans Voicemeeter installé | l'assistant propose les pages officielles de Banana et de Potato ; aucun plantage |
| W2 | Installer Voicemeeter, redémarrer, lancer la console | bouton « Démarrer » pour l'édition installée, puis connexion |
| W3 | Lancer avec Voicemeeter Standard ouvert | refus expliqué en clair |
| W4 | Bouger les faders de Voicemeeter, puis ceux de la console | l'autre suit, sans à-coup ni retour en arrière |
| W5 | Jouer de la musique vers « Voicemeeter Input » | voie 7/8 active, égaliseur audible |
| W6 | Ajouter une réverbération en insert, puis sur FX 1 | audible ; latence affichée ; pas de craquement |
| W7 | Fermer Voicemeeter, attendre 10 s, le rouvrir | perte signalée, reconnexion seule, réglages de Voicemeeter conservés |
| W8 | Changer la taille de bloc et la fréquence dans Voicemeeter | l'audio reprend en moins d'une seconde |
| W9 | Laisser une autre application prendre les inserts | son nom apparaît ; reprise dès qu'elle les rend |
| W10 | Fenêtre d'activation de Voicemeeter affichée | la console attend ou signale, et **n'interagit pas** avec elle |
| W11 | Débrancher puis rebrancher la carte son A1 | l'audio reprend sans relancer la console |
| W12 | Banana : bouger chaque fader, puis les boutons A1 à B2 | le bon strip et le bon bus bougent dans Banana |
| W13 | Banana : voies 4 et 5, retour USB, A4, A5 et B3 | grisés ; choisir une autre entrée rend la voie utilisable |
| W14 | Banana : un effet sur la voie 9/10, son envoyé vers « Voicemeeter AUX Input » | effet audible sur cette voie seulement |
| W15 | Fermer Banana, lancer Potato sans quitter la console | reconnexion seule, plus rien de grisé, scène intacte |

## 3. Linux

| # | Action | Résultat attendu |
|---|---|---|
| L1 | Ubuntu, Fedora et Arch, sessions X11 et Wayland | la console s'ouvre, le son passe |
| L2 | Réglages du son du système | trois sorties et trois micros « Console 1202 » |
| L3 | Choisir « Console 1202 - Sortie B1 » comme micro dans Discord ou OBS | le mixage y arrive |
| L4 | `systemctl --user restart pipewire` pendant la lecture | reconnexion seule |
| L5 | Brancher et débrancher une carte USB affectée à A1 | la liaison revient avec elle |
| L6 | `PIPEWIRE_LATENCY=128/48000` | bloc de 128 affiché ; peu ou pas de décrochages |
| L7 | Quitter | plus aucun périphérique « Console 1202 » |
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

## 5. Fidélité à la console

Avec la console ou son manuel sous les yeux : ordre des 16 effets, valeur du PAD, seuils et nombre
des LED, teintes des potards, sérigraphie. Corriger `src/core/model/ConsoleSpec.h` et `src/ui/Theme.h`.

## 6. Endurance et performance

- Huit heures de lecture avec huit plugins : décrochages, mémoire et CPU stables.
- Bloc de 128 à 48 kHz : CPU de la barre d'état sous 50 %, aucun slot coupé pour surcharge.
