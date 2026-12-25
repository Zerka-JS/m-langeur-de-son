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
- **Retard du son réglable** : délai de chaque sortie et taille des tampons de Voicemeeter, sans quitter la console.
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

## Le son arrive en retard ?

![Retard et délais](docs/images/delais.png)

Le bouton RETARD des platines, ou Réglages > Retard et délais du son, montre ce qui retarde la sortie
principale. SUPPRIMER LES DÉLAIS enlève le délai que Voicemeeter ajoute aux sorties (jusqu'à 500 ms) ;
RAPIDE raccourcit ses tampons. Un tampon de 512 échantillons ne dure que 10,7 ms.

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

Projet indépendant, sans lien avec Thomann, VB-Audio ni Steinberg. « the t.mix », « Voicemeeter » et
« VST » appartiennent à leurs propriétaires respectifs. Voicemeeter est un donationware : ce projet
respecte sa licence et ne la contourne d'aucune façon.
