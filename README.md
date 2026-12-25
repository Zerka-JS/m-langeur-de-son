# Console 1202

Console de mixage virtuelle pour Windows et Linux, d'après l'ergonomie de la **the t.mix
xmix 1202 FX USB**, avec un rack d'effets VST2/VST3.

![Mixeur](docs/images/mixeur.png)

- **Windows** : pilote [Voicemeeter Banana](https://vb-audio.com/Voicemeeter/banana.htm) ou
  [Potato](https://vb-audio.com/Voicemeeter/potato.htm) par son API Remote officielle. L'un des deux doit être installé.
- **Linux** : crée ses propres entrées et sorties virtuelles dans PipeWire, ou se replie sur JACK. Ni
  Wine, ni émulation.
- **Même console partout** : mêmes voies, mêmes bus A1–A5 et B1–B3, mêmes scènes JSON.
- **VST dans chaque colonne** : voies, retour USB, quatre bus d'effets et master. Les effets
  s'ajoutent, se glissent d'une colonne à l'autre, en série ou en parallèle, latence compensée.
- **Studio** : pistes, clips, enregistrement, automation et export, à la manière d'un Cubase simplifié.
- **Platines DJ** : deux platines avec tempo détecté, synchro, boucles, repères et effets, à la manière
  de Virtual DJ.
- **Retour de la voix réglable** : le retard entre le micro et A1, A2, A3, affiché à côté de chaque sortie et
  ramené au minimum d'un bouton, sans quitter la console.
- **Correction du casque** : la courbe de votre modèle, cherchée dans la base libre
  [AutoEq](https://github.com/jaakkopasanen/AutoEq), appliquée à la sortie de votre choix.
- **Le mélangeur toujours là** : à côté du studio et des platines, il reste affiché avec son bouton
  COUPER TOUT. Changer de vue n'arrête rien de ce qui joue.

## Studio

![Studio](docs/images/studio.png)

Déposez des fichiers audio sur la ligne de temps, ou armez une piste (R) et enregistrez une voie de la
console. Chaque piste arrive dans la voie du mélangeur de votre choix et profite de ses VST.

## Platines DJ

![Platines DJ](docs/images/platines.png)

Choisissez un morceau dans la liste, bouton A ou B, puis PLAY. SYNC cale son tempo et ses temps sur
l'autre platine.

## Vous vous entendez en retard ?

![Retour de la voix et délais](docs/images/delais.png)

Cliquez sur les millisecondes affichées à côté de A1, A2 ou A3, ou Réglages > Retour de la voix et délais.
RETARD AU MINIMUM fait tout d'un coup : délais à zéro, tampons au plus court, cartes sorties du pilote MME.
Si le son craque, passez sur ÉQUILIBRÉ. Un tampon de 512 échantillons dure 10,7 ms, et il en faut un pour le
micro et un pour la sortie.

## Corriger le son du casque

![Correction du casque](docs/images/casque.png)

Le bouton EQ d'une sortie A ouvre la recherche. Tapez le modèle, double-cliquez : le profil est téléchargé et
appliqué. Le bouton EQ sert ensuite à comparer avec et sans. Un fichier « ParametricEQ.txt », ou une
correction d'Equalizer APO ou de REW, s'importe aussi. Les enregistrements et les sorties B gardent le son d'origine.

## Console fidèle

![Console fidèle](docs/images/console-fidele.png)

Les seules commandes de la console d'origine.

## Démarrer

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release      # Windows : -A x64 à la place de -G Ninja
cmake --build build --config Release
```

Paquets à installer, options et dépannage : [docs/BUILD.md](docs/BUILD.md). Pour découvrir
l'interface sans moteur audio : `Console1202 --demo`.

## Documentation

| | |
|---|---|
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | trajet du signal, threads, moteurs de routage, arborescence, scènes |
| [COMPROMIS.md](docs/COMPROMIS.md) | licences JUCE et VST2, X11 et Wayland, latence, écarts avec la console |
| [UI_SPEC.md](docs/UI_SPEC.md) | composants et gestes |
| [BUILD.md](docs/BUILD.md) | compilation sous Windows et Linux |
| [TEST_PLAN.md](docs/TEST_PLAN.md) | tests automatiques et vérifications à faire sur de vraies machines |

## État

Version 0.1. Le studio et les platines sont testés avec le moteur simulé et sous Linux ; ils restent à
essayer avec de vraies cartes son. La logique Voicemeeter, Banana et Potato, est testée contre un simulateur, **pas encore
contre un vrai Voicemeeter** ; le VST2 n'a pas été compilé, faute de SDK. Le détail est dans le plan de tests.

## Licence et marques

Aucune licence n'est encore choisie pour ce dépôt ; JUCE impose l'AGPLv3 ou une licence commerciale
(voir [COMPROMIS.md](docs/COMPROMIS.md)).

Les profils de casque viennent d'[AutoEq](https://github.com/jaakkopasanen/AutoEq) (licence MIT), téléchargés à
la demande et non fournis ici.

Projet indépendant, sans lien avec Thomann, VB-Audio ni Steinberg. « the t.mix », « Voicemeeter » et
« VST » appartiennent à leurs propriétaires respectifs. Voicemeeter est un donationware : ce projet
respecte sa licence et ne la contourne d'aucune façon.
