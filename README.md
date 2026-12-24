<img src="assets/logo.svg" width="112" alt="Logo : un M dont les jambes sont deux faders">

# Mixeur 2027

Console de mixage virtuelle pour Windows et Linux, d'après l'ergonomie de la **the t.mix
xmix 1202 FX USB**, avec un rack d'effets VST2/VST3.

![Mixeur](docs/images/mixeur.png)

- **Windows** : pilote Voicemeeter [Banana](https://vb-audio.com/Voicemeeter/banana.htm) ou
  [Potato](https://vb-audio.com/Voicemeeter/potato.htm) par son API Remote officielle. L'édition est
  reconnue toute seule ; ce que Banana n'a pas est grisé. Voicemeeter doit être installé.
- **Linux** : crée ses propres entrées et sorties virtuelles dans PipeWire, ou se replie sur JACK. Ni
  Wine, ni émulation.
- **Même console partout** : mêmes voies, mêmes bus A1–A5 et B1–B3, mêmes scènes JSON.
- **VST dans chaque colonne** : voies, retour USB, quatre bus d'effets et master. Les effets
  s'ajoutent, se glissent d'une colonne à l'autre, en série ou en parallèle, latence compensée.
- **Deux vues** : le mixeur ci-dessus, ou les seules commandes de la console d'origine.

![Console fidèle](docs/images/console-fidele.png)

## Démarrer

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release      # Windows : -A x64 à la place de -G Ninja
cmake --build build --config Release
```

Paquets à installer, options et dépannage : [docs/BUILD.md](docs/BUILD.md). Pour découvrir
l'interface sans moteur audio : `Mixeur2027 --demo`, ou `--demo-banana` pour la voir avec les
entrées et les bus de Banana.

## Documentation

| | |
|---|---|
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | trajet du signal, threads, moteurs de routage, arborescence, scènes |
| [COMPROMIS.md](docs/COMPROMIS.md) | licences JUCE et VST2, X11 et Wayland, latence, écarts avec la console |
| [UI_SPEC.md](docs/UI_SPEC.md) | composants et gestes |
| [BUILD.md](docs/BUILD.md) | compilation sous Windows et Linux |
| [TEST_PLAN.md](docs/TEST_PLAN.md) | tests automatiques et vérifications à faire sur de vraies machines |

## État

Version 0.1. La logique Voicemeeter est testée contre un simulateur, **pas encore contre un vrai
Voicemeeter**, Banana ou Potato ; le VST2 n'a pas été compilé, faute de SDK. Le détail est dans le plan de tests.

## Licence et marques

Aucune licence n'est encore choisie pour ce dépôt ; JUCE impose l'AGPLv3 ou une licence commerciale
(voir [COMPROMIS.md](docs/COMPROMIS.md)).

Projet indépendant, sans lien avec Thomann, VB-Audio ni Steinberg. « the t.mix », « Voicemeeter » et
« VST » appartiennent à leurs propriétaires respectifs. Voicemeeter est un donationware : ce projet
respecte sa licence et ne la contourne d'aucune façon.
