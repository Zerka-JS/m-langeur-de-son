# Compiler et installer

JUCE, nlohmann/json et doctest sont téléchargés par CMake si besoin. La première configuration prend
quelques minutes.

## Windows

**Prérequis**

- Windows 10 ou 11, 64 bits.
- Visual Studio 2022 ou 2026, charge de travail « Développement Desktop en C++ ». MinGW n'est pas accepté par JUCE.
- CMake 3.24 ou plus récent (fourni avec Visual Studio), Git.
- Pour l'utiliser : [Voicemeeter Banana](https://vb-audio.com/Voicemeeter/banana.htm) ou
  [Potato](https://vb-audio.com/Voicemeeter/potato.htm), installé avec son programme officiel, puis un redémarrage du PC.

**Compilation**, depuis « Developer PowerShell for VS » :

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\src\app\Mixeur2027_artefacts\Release\Mixeur2027.exe
```

Le `.exe` se suffit à lui-même : on peut le copier sur un autre PC. Celui de la CI se télécharge en bas
de la page de chaque compilation (GitHub > Actions, `mixeur2027-windows-x64`).

On peut aussi ouvrir le dossier directement dans Visual Studio (« Ouvrir un dossier local »).

Aucun fichier de VB-Audio n'est nécessaire pour compiler : la DLL de l'API Remote installée avec
Voicemeeter est chargée au lancement.

## Linux

**Prérequis** : GCC 12 ou Clang 16 au minimum, CMake 3.24, Ninja, pkg-config. Les paquets de chaque distribution
sont dans le [guide](GUIDE.md#1-les-paquets-selon-votre-distribution). `.github/workflows/guide.yml` les essaie, avec le
reste de l'installation, sur des images neuves.

**Compilation**

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure      # sans écran : xvfb-run -a ctest ...
./build/src/app/Mixeur2027_artefacts/Release/Mixeur2027
sudo cmake --install build --component mixeur2027   # facultatif : programme, icône et entrée de menu
```

libcurl est facultative : sans elle, la recherche de profils de casque est indisponible, l'import de fichiers reste.

**Pour l'utiliser** : PipeWire avec WirePlumber, par défaut sur les distributions récentes.

```bash
systemctl --user enable --now pipewire pipewire-pulse wireplumber
```

La priorité temps réel passe par RTKit, normalement déjà installé. Sans lui, l'audio fonctionne
mais résiste moins bien à la charge.

## Options CMake

| Option | Défaut | Rôle |
|---|---|---|
| `MIXEUR2027_BUILD_APP` | `ON` | `OFF` : cœur et tests seuls, sans JUCE (compilation très rapide) |
| `MIXEUR2027_BUILD_TESTS` | `ON` | tests |
| `MIXEUR2027_WARNINGS_AS_ERRORS` | `OFF` | activé dans la CI |
| `MIXEUR2027_JUCE_DIR` | vide | copie locale de JUCE 9, pour compiler hors ligne |
| `MIXEUR2027_VST2_SDK_DIR` | vide | active VST2 ; voir [COMPROMIS.md](COMPROMIS.md) |

## Options de l'application

| Option | Rôle |
|---|---|
| `--demo` | moteur simulé, sans Voicemeeter ni serveur audio ; réglages séparés |
| `--demo --banana` | la même chose, avec les voies et les bus de Voicemeeter Banana |

## En cas de problème

| Symptôme | Piste |
|---|---|
| « En attente du moteur audio » | suivre l'assistant ; il se ferme seul dès la connexion |
| Les entrées virtuelles n'apparaissent pas (Linux) | WirePlumber est-il lancé ? `systemctl --user status wireplumber` |
| « Les points d'insertion de Voicemeeter sont déjà pris » (Windows) | fermer l'application nommée |
| Le son ou la voix arrive en retard | Réglages > Retour de la voix et délais > RETARD AU MINIMUM ; puis casque Bluetooth, « Écouter ce périphérique » de Windows |
| « On n'entend pas cette platine » | suivre la raison affichée, le plus souvent allumer A1 sur sa voie |
| Craquements | Retour de la voix et délais : décocher « swift », puis ÉQUILIBRÉ ou SÛR ; regarder le CPU de chaque slot |
| Un plugin n'apparaît pas | Réglages > Périphériques et plugins : dossiers analysés, fichiers bloqués |
| Un plugin 32 bits | non pris en charge |
