# ReVA : réalité augmentée sur une feuille A4

ReVA détecte une feuille A4 blanche dans une image, une vidéo ou un flux caméra, estime sa pose 3D (OpenCV, `solvePnP`) et superpose une scène OpenGL alignée sur la feuille :

- une **scène AR de démonstration** : cube éclairé, axes du repère et cercles aux coins (touche `C`) ;
- un **jeu de rythme** dont l'entrée est l'**inclinaison de la feuille** : pencher la feuille vers la flèche qui arrive ;
- en option, l'affichage dans un **casque Meta Quest 3S** (voir [quest/README.md](quest/README.md)).

Documentation :

| Document | Contenu |
|---|---|
| Ce README | installation, utilisation, journal de développement, architecture |
| [docs/tests.md](docs/tests.md) | protocole de test sur données réelles et résultats mesurés |
| Doxygen (`doxygen Doxyfile`) | référence du code : classes, fonctions, paramètres (`build/doc/html/index.html`) |

# Installation

Dépendances : CMake ≥ 3.10, compilateur C++17, OpenCV (4 ou 5), GLFW 3, GLEW, GLM, nlohmann_json. Optionnel : Doxygen (documentation).

**Linux / Nix** : `nix-shell` (ou `nix develop`) fournit tout l'environnement.

**Windows (MSYS2 UCRT64)** :

```bash
pacman -S mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,opencv,glfw,glew,glm,nlohmann-json,miniaudio,doxygen}
```

Compilation (toutes plateformes) :

```bash
mkdir build && cd build
cmake ..            # ajouter -G Ninja sous MSYS2
cmake --build .     # CoursOpenCv (application), reva_tests, reva_bench
```

Les programmes se lancent depuis `build/` : les chemins par défaut (`../assets`, `../input_camera.yaml`) sont relatifs à ce dossier.

# Utilisation

```bash
./CoursOpenCv [source] [camera.yaml] [map.json] [latence_ms] [options]
```

`source` : numéro de caméra (`0`), périphérique (`/dev/video9` pour DroidCam), **image fixe** (`.jpg`, `.png`, `.bmp`...), fichier vidéo ou URL (caméra du Quest `http://127.0.0.1:8080/`, flux DroidCam...). `camera.yaml` peut valoir `auto` pour récupérer la calibration du casque. Par défaut : `0`, `../input_camera.yaml`, pas de map (menu, voir ci-dessous), 140 ms. Avec une map en argument, la partie démarre directement (scripts, duel) ; `''` permet de sauter l'argument pour donner la latence.

| Option | Effet |
|---|---|
| `--enregistrer f.avi` | enregistre la fenêtre OpenGL dès le lancement (`.avi` : MJPG, `.mp4` : mp4v) |
| `--fps` | affiche le panneau FPS dès le lancement (touche `F`) |
| `--ra` / `--sans-ra` | force l'affichage de la scène AR (par défaut : affichée pour une image ou une vidéo, masquée pour une caméra) |
| `--miroir` / `--sans-miroir` | force la vue miroir (par défaut : caméras locales seulement) |
| `--vr` | mode VR dès le lancement (touche `B`) |
| `--casque ip[:port]` | envoie la pose et l'image du jeu à l'app Quest (voir [quest/README.md](quest/README.md)) |
| `--son-pc` | garde le son sur le PC avec `--casque` |
| `--donnees dir` | enregistre chaque partie jouée (tilt, notes, jugements, score) dans `dir` pour entraîner l'IA |
| `--ia-modele dir` | l'IA (`policy.bin` + `policy.json` de `tools/train.py`) joue à la place du tilt ; `REVA_IA_DEBUG=1` affiche ses actions |
| `--spectateur` | avec `--ia-modele` : sans caméra, feuille virtuelle penchée par l'IA sur fond VR ; seul argument : la map |

### Menu : options, map, mode

Sans map en argument, le jeu s'ouvre sur un menu affiché dans la fenêtre et dans le casque : **Démarrer → choix de la map** (→ choix du mode, seulement si la map en a plusieurs), **Options**, **Classements**, **Quitter**. On s'y déplace au clavier : `↑`/`↓` pour choisir, `Entrée` ou `→` pour valider, `Retour arrière` ou `←` pour revenir. Avec le casque (`--casque`), on utilise les **manettes du Quest** : stick haut/bas pour choisir, `A`/`X` ou la gâchette pour valider, `B`/`Y` pour revenir. Le bouton menu de la manette gauche ramène au menu en jeu, et `A`/`X` rejoue en fin de partie. Ça marche même si la feuille est mal détectée. En jeu, `M` ramène au menu.

**Options → Contrôle** : *Inclinaison* (par défaut : être penché du bon côté quand la note arrive) ou *Tap + retour* (entrer dans la direction au bon moment puis revenir au neutre). En jeu, `H` change aussi de contrôle, et l'option suit.

**Classements** : un classement par map (un par mode si la map en a plusieurs), les 10 meilleurs scores. À la fin d'une partie réussie, le jeu demande un pseudo (12 caractères, le précédent est proposé) : `Entrée` enregistre le score, sous le nom *Anonyme* si le pseudo est vide, et `Tab` continue sans enregistrer (manettes : `A`/`X` et `B`/`Y`). Pendant la saisie, les raccourcis lettres sont désactivés. Les parties échouées et celles de l'IA ne sont pas classées.

Les scores sont gardés dans `assets/leaderboard.csv` (créé au premier score, code : `game/leaderboard.hpp`), qui s'ouvre directement dans Excel : une ligne par partie, toutes maps confondues. Le classement ne montre que la meilleure partie de chaque pseudo. Pour retirer un score, supprimer sa ligne et réenregistrer en CSV (séparateur `;`). Si le fichier est ouvert dans Excel, le score reste en mémoire et l'écriture est retentée au score suivant, à l'ouverture d'un classement et en quittant. Une map est reconnue par son chemin dans `assets/maps` : changer son titre garde ses scores, renommer son dossier non.

Le menu liste le dossier `assets/maps` (code : `game/mapCatalog.hpp`, `game/menu.hpp`) :

- **un fichier `.json` à la racine** ou **un dossier avec `map.json`** : une map avec un seul mode, *Normal*. Son titre est le champ `"title"` du chart, sinon le nom du fichier ;
- **un dossier avec `info.json`** : un titre et des modes explicites. Un mode est un chart (fichier de notes, chemin relatif au dossier), avec en option une approche imposée. C'est là qu'on ajoutera les modes plus tard :

```json
{
  "title": "Ma musique",
  "modes": [
    {"name": "Normal", "chart": "map.json"},
    {"name": "Facile", "chart": "easy.json", "approach_s": 3.0}
  ]
}
```

Pour ajouter une map, il suffit de déposer son dossier (ou son `.json`) dans `assets/maps`. Un chart cité par un `info.json` n'apparaît pas une seconde fois comme map à part. `{"hidden": true}` masque un dossier : c'est le cas de `digital-scream` (le chart facile de DIGITAL SCREAM, gardé pour les outils IA). Le HUD n'affiche que l'ASCII : les accents des titres sont retirés.

Les raccourcis lettres suivent la disposition du clavier (AZERTY compris) : `Q` quitte, `M` ouvre le menu, etc., d'après la lettre imprimée sur la touche.

### Mode duel (deux joueurs)

Deux instances du jeu, une fenêtre par joueur, sur la même machine. Chaque joueur a sa propre
source (webcam, caméra du casque ou IA), sa calibration, son casque et son score. Les
instances s'échangent seulement leur état (score, combo, PV) par UDP sur 127.0.0.1 :

```sh
cd build
./CoursOpenCv --duel 1 <args du joueur 1>      # dans un terminal
./CoursOpenCv --duel 2 <args du joueur 2>      # dans un autre (ou tools/duel.sh "..." "...")
```

Chacun calibre sa feuille ; quand les deux sont prêts, le départ est commun (3 s). Le panneau
en haut à gauche montre le score de l'adversaire et l'écart ; à la fin, VICTOIRE / DEFAITE /
EGALITE (celui qui n'a pas échoué gagne, sinon le meilleur score). `R` rejoue : les deux
joueurs doivent rejouer. Le joueur 2 sans casque n'a pas de son (une seule musique, côté PC du
joueur 1). Port de base : `--duel-port` (47100 + numéro - 1).

| Combinaison | Joueur 1 | Joueur 2 |
|---|---|---|
| Humain contre IA | `0 camera.yaml map.json` | `--ia-modele modele_rl --spectateur map.json` |
| Deux webcams | `0 cam0.yaml map.json` | `1 cam1.yaml map.json` |
| Casque + webcam | `http://127.0.0.1:8080/ auto map.json --casque 127.0.0.1:18081` | `0 cam.yaml map.json` |
| Deux casques | `http://127.0.0.1:8080/ auto map.json --casque 127.0.0.1:18081` | `http://127.0.0.1:8082/ auto map.json --casque 127.0.0.1:18083` |

Avec deux casques branchés en USB, `quest/build.sh` installe sur les deux et relie les ports par casque (n°i : caméra `8080+2i`, pose `<pose>+2i`) ; il affiche les commandes `--duel` à lancer. `SERIAL="s1 s2"` limite à certains casques (`adb devices`).
| IA contre IA | `--ia-modele modele_rl --spectateur map.json` | `--ia-modele modele --spectateur map.json` |

### Entraînement par renforcement (IA)

```sh
nix develop
cmake -S . -B build && cmake --build build      # construit build/libreva_rlenv.so
python3 tools/rl.py build/modele_rl --ouvrir    # PPO sur maps aléatoires + tableau de bord
./build/CoursOpenCv --ia-modele build/modele_rl --spectateur assets/maps/demo.json
```

Le tableau de bord (http://127.0.0.1:8765) montre en direct le score (entraînement et
validation), la répartition des jugements, la récompense, l'exploration, la validation par
map (dont les vraies maps, jamais vues à l'entraînement) et un replay de l'IA sur une map
fixe (avant entraînement, dernier, meilleur). Le meilleur modèle est écrit dans
`build/modele_rl/` (`policy.bin`/`policy.json`), le dernier dans `dernier/`.
| `-h`, `--help` | aide |

Exemples, avec les données du sujet ([input.jpg](https://mavromatis.org/ravm/input.jpg), [input.mp4](https://mavromatis.org/ravm/input.mp4), [input_camera.yaml](https://mavromatis.org/ravm/input_camera.yaml)) placées dans `data/` :

```bash
./CoursOpenCv ../data/input.jpg ../data/input_camera.yaml          # image fixe
./CoursOpenCv ../data/input.mp4 ../data/input_camera.yaml          # vidéo (rejouée en boucle)
./CoursOpenCv 0 ../input_camera.yaml --enregistrer partie.avi      # webcam, partie enregistrée
```

Une image fixe est traitée comme une vidéo immobile : la chaîne complète (détection, filtres, pose, rendu, jeu) tourne sur la même image à 30 images/s.

En cas d'erreur fatale, le programme affiche un message et sort avec un code propre au type d'erreur (exceptions `reva::Error`, voir `include/errors.hpp`) : 2 source illisible, 3 calibration, 4 map, 5 OpenGL, 1 autre.

| Touche | Action |
|---|---|
| `Échap` | quitter |
| `M` | retour au menu (choix du mode de la map jouée) |
| `Espace` | pause / reprise (avec décompte) |
| `R` | recommencer |
| `H` | changer de mode (position / tap + retour), relance la map |
| `N` | nouveau neutre (tenir la feuille immobile) |
| `X` / `Y` | inverser l’axe gauche-droite / haut-bas |
| `PageUp` / `PageDown` | latence compensée ±5 ms |
| `Début` / `Fin` (ou `+` / `-` du pavé) | notes visibles plus tôt / plus tard (approche ±0,25 s, 2,5 s par défaut) |
| `V` | notes depuis les bords de l'image / depuis le bord de la feuille |
| `C` | scène AR : cube éclairé, axes X/Y/Z, cercles colorés aux coins |
| `E` | démarrer / arrêter l'enregistrement vidéo (`enregistrement_NNN.avi`, point rouge clignotant pendant l'enregistrement) |
| `F` | panneau FPS en haut à gauche, aussi dans le casque (voir ci-dessous) |
| `F12` | capture de la fenêtre (`capture_NNN.png`) |
| `P` / `T` | passthrough (fond caméra) / plan de référence du tilt |
| `G` | jeu en vue de dessus fixe : les flèches restent dans le plan de référence au lieu de suivre la feuille (plus lisible avec une caméra de dessus) |
| `B` | mode VR : la skybox `assets/skybox.png` remplace l'image caméra en fond (aussi dans le casque) |
| `D` | fenêtres de debug OpenCV |
| flèches | taps clavier (debug) |

Panneau FPS (touche `F`), mis à jour toutes les 0,5 s :

| Ligne | Mesure |
|---|---|
| `Rendu` | images affichées par seconde dans la fenêtre OpenGL |
| `Vision` | images analysées par seconde (détection + pose) et temps d'analyse moyen d'une image |
| `Camera` | images lues sur la source par seconde (caméra, vidéo, flux du casque) |
| `Latence` | âge moyen de l'image analysée au moment de l'affichage (capture → rendu) |
| `Casque` | images du jeu envoyées au casque par seconde (avec `--casque` seulement, ~30 au maximum) |

Avec `--casque`, le panneau est aussi dessiné dans l'image envoyée au casque : il apparaît posé dans le plan de la feuille, dans le coin haut-gauche de la zone affichée (environ 15 × 9 cm, à 45 cm à gauche et 30 cm au-dessus du centre de la feuille).

Code couleur des coins, identique dans la scène AR, la fenêtre de debug et `reva_bench` : **0 rouge** (haut-gauche), **1 vert** (haut-droit), **2 bleu** (bas-droit), **3 jaune** (bas-gauche). Axes : X rouge, Y vert, Z bleu.

## Tests

```bash
./reva_tests                                                  # tests unitaires (ni caméra ni fenêtre)
./reva_bench ../data/input.jpg ../data/input_camera.yaml --sortie resultat.png
./reva_bench ../data/input.mp4 ../data/input_camera.yaml --sortie resultat.avi
./reva_bench 0 ../input_camera.yaml --afficher --images 600   # caméra en direct
```

`reva_bench` fait tourner la chaîne de suivi seule et affiche le taux de détection, la part de poses fiables (reprojection < 5 px), les pertes de suivi, l'erreur de reprojection (moyenne, médiane, max), le temps de traitement et la stabilité de la pose. Protocole complet et résultats : [docs/tests.md](docs/tests.md).

## Documentation du code

```bash
doxygen Doxyfile                 # depuis la racine du dépôt
cmake --build build --target doc # ou via CMake (si Doxygen est trouvé)
```

Ouvrir ensuite `build/doc/html/index.html`. Les paramètres réglables sont regroupés dans `include/config.hpp` (namespace `reva::config`).

**Vue miroir** : par défaut seulement pour une caméra locale (`0`, `/dev/videoN`) ; une image ou une vidéo s'affiche telle quelle (`--miroir` / `--sans-miroir` pour forcer). La caméra est face au joueur (axe optique horizontal) et l'image est renvoyée comme dans un miroir : le côté droit du joueur apparaît à droite de l'écran. Le flip est appliqué à la source (`VisionProcessor::getFrame`), et les intrinsèques sont adaptées automatiquement dans `loadCameraParams` : `cx' = W - cx` et `p2' = -p2` (distorsion radiale `k1,k2,k3` et `p1` inchangés). Détection, pose, tilt, fond OpenGL et fenêtres de debug travaillent donc sur la même vue miroir. Le tilt est mesuré par rapport à l'axe optique de la caméra (pas la gravité) : si la webcam est inclinée, les directions tournent avec elle. Si un axe paraît inversé selon le geste réel : touches `X` / `Y`.

Map : `{"approach_s": 1.5, "bpm": 120, "audio": "morceau.ogg", "notes": [{"t": 500, "dir": 2}, ...]}` (t = ms, dir : 0=up 1=down 2=left 3=right). Note longue (hold) : ajouter `"end"` en ms. `audio` est optionnel et relatif à la map, `audio_offset_ms` (positif = la musique est avancée) compense un silence en début de fichier ; sans lui, un rythme est synthétisé au `bpm`. `tilt.json` espace les notes de 1 s (le temps de revenir au neutre), `demo.json` garde une note toutes les 0,5 s.

Importer une map osu!mania 4K : `tools/osz2map.py fichier.osz assets/maps/nom` (colonnes = gauche, bas, haut, droite).

# Journal

## 1. Trouver la feuille (`findPaperSheet`)

On passe l'image en noir et blanc, puis on garde seulement les zones très claires (seuil à 180). MSER repère les grandes zones claires (entre 40 000 et 500 000 pixels) et on prend la plus grosse. Le rectangle vert, c'est la boîte autour de cette zone. Ce qu'il y a dans la boîte est affiché dans la fenêtre `mask`.

![Rectangle vert et masque](images/Detection.png)

Le masque n'est pas toujours propre : ici il a des trous à cause de l'ombre.

![Masque avec des trous](images/Problemes.png)

## 2. Trouver les 4 coins (`main.cpp`, `orderCorners`)

On prend le plus grand contour du masque et on le simplifie (`approxPolyDP`) jusqu'à n'avoir que 4 points. Ensuite on numérote les coins de 0 à 3 dans le sens horaire en repère écran : 0 = haut-gauche, 1 = haut-droit, 2 = bas-droit, 3 = bas-gauche.

![Coins numérotés de 0 à 3](images/Approx_Poly.png)

## 3. Calculer la position de la feuille (`estimatePose`)

On dit à OpenCV que ces 4 coins sont ceux d'une feuille A4 (297 × 210 mm). `solvePnP` calcule alors où est la feuille et comment elle est tournée par rapport à la caméra. Il utilise les réglages de la caméra du fichier `input_camera.yaml`. Pour vérifier que c'est bon, `drawBase` dessine un carré de 100 mm (en bleu) posé sur la feuille.

![Carré de 100 mm dessiné sur la feuille](images/Estimation.png)


## 4. Passage de MSER à la croissance de région

Lors des tests, MSER s'est révélé un peu lent, donc nous sommes passés à une croissance de région. C'est moins précis que MSER, mais environ 4x plus rapide : 40 ms pour MSER contre 10 ms pour la croissance de région (RG).  
En vert : MSER, en rouge : RG.
![Comparaison](images/RGvsMSER.png)


## 5. Test de robustesse

Nous avons testé le programme sur différentes vidéos autres que celles fournies ainsi que sur la webcam en temps réel. Les résultats sont, dans les conditions idéales, satisfaisantes. Cepedandant il existe des cas oû la detection ne se passe pas bien. Cela necessite encore un peu de travail : érosion, estimation de position.
Il y a aussi des cas ou les axes sont inversés au milleu d'un mouvement. Nous avons pas encore trouvé la cause de ce comportement.
![effet de bord](images/unbonquad.png)


## 6. Amélioration des performances

Pour accelerer le traitement des frames, surtout en le temps réel, nous reduisons la taille des frames de moitié. Permettant un grand boost de vitesse.
![petiteFenetre](images/fast.png)


## 7. Passage à la 3D

Nous avons implémenté un affichage basique d’un cube à partir du plan obtenu avec OpenCV.
![3d](images/LeDebutDeLa3d.png)

## 8. Filtre de Kalman

Nous avons ajouté un filtre de Kalman qui suit les points du quadrilatère détecté et permettra dans le futur de lisser leurs positions.

[Voir la vidéo](images/kalman.mp4)


## 9. Création d’une architecture propre

Le code est séparé en modules, avec la même arborescence dans `src/` et `include/` :

| Module | Rôle |
|---|---|
| `vision/vision.*` | classe `reva::VisionProcessor` : capture, calibration, masque, contours, quad |
| `vision/utils.*` | `toGrayScale`, `growRegion`, `findPaperSheet` (déclarations + implémentations) |
| `pose/pose.*` | calibration, ordre des coins, points objet, `estimatePose`, cube 2D de debug |
| `pose/prediction.*` | `PointPredictor` : filtre de Kalman par coin |
| `pose/smoothing.*` | `PoseSmoother` : continuité des coins + lissage de la pose |
| `pose/tracker.*` | `SheetTracker` : image → pose + tilt (sans thread) |
| `pose/trackingThread.*` | threads capture et vision ; le rendu n’attend jamais la caméra |
| `pose/tilt.*` | `TiltDetector` : inclinaison de la feuille (angles, directions actives, taps) |
| `game/game.*` | `RhythmGame` : logique du jeu (notes, jugement, score, HP) — sans OpenGL |
| `game/session.*` | `GameClock` (pause, décompte) et `GameSession` (déroulement) |
| `game/leaderboard.*` | `Leaderboard` : classements par map, gardés dans `assets/leaderboard.csv` |
| `game/dataset.*` | `DatasetRecorder` : enregistrement des parties (tilt, notes, jugements) pour l'IA |
| `audio/audio.*` | musique, métronome et sons (miniaudio) |
| `game/mapLoader.*` | maps JSON + générateur `genMap` |
| `rendering/renderer.hpp` | API OpenGL : fenêtre, passthrough, scène AR, sprites, enregistrement, commandes clavier |
| `rendering/glCube.cpp` | rendu OpenGL : passthrough, feuille 3D, scène AR (Blinn-Phong) et sprites du jeu |
| `net/*` | sockets, flux MJPEG du Quest, liaison casque (`HeadsetLink`) |
| `config.hpp` | namespace `reva::config` : paramètres réglables (A4, vision, suivi, scène AR, enregistrement, valeurs par défaut) |
| `errors.hpp` | exceptions typées `reva::Error` → `SourceError`, `CalibrationError`, `MapError`, `GraphicsError` |
| `tools/bench.cpp` | `reva_bench` : validation du suivi sur image, vidéo ou caméra, sans fenêtre |
| `tests/tests.cpp` | `reva_tests` : tests unitaires (tilt, pose, calibration, partie, holds) |

## 10. Passthrough vidéo

La fenêtre OpenGL affiche en fond l'image de la caméra (quad plein écran texturé, upload `glTexSubImage2D` par frame), puis la feuille (quad blanc) et le jeu par-dessus : le jeu est superposé à la réalité. Touche `p` pour activer/désactiver (gérée par GLFW, comme toutes les touches du jeu).

![passthrough](images/LeDebutDeLa3d.png)

## 11. Jeu de rythme 1K à inclinaison

Le réceptacle au centre de la feuille s’oriente en continu selon l’inclinaison (et passe en version « pressée » quand une direction est tenue) : c’est le feedback visuel permanent. Les notes-flèches (`Arrow-note`) arrivent des 4 bords de la feuille et voyagent vers le centre ; leur direction est le côté d’où elles viennent, donc la direction dans laquelle il faut pencher la feuille. L’input principal est l’inclinaison ; le clavier (flèches) reste disponible en debug.

- Inclinaison : `TiltDetector` mesure la normale de la feuille par rapport à un **neutre** (0,8 s d’immobilité au début, touche `N` pour le refaire). Pencher = repousser un bord, qui s’éloigne de la caméra. Seule la normale compte : ni la numérotation des coins ni la rotation dans le plan n’interviennent. Angles lissés par un filtre One Euro (peu de retard en mouvement).
- Repère : `orderCorners` ancre en repère **écran** (0 = TL, 1 = TR, 2 = BR, 3 = BL de l’image). Les dimensions objet suivent l’orientation affichée : paysage 297×210, portrait 210×297. L’axe local Y pointe donc vers le haut de l’écran, et les spawns des notes suivent les bords réels de la feuille.
- Plan de référence du tilt : dans la fenêtre OpenGL, un quad semi-transparent perpendiculaire à l’axe optique est centré sur la feuille, avec les axes X (rouge), Y (vert) et Z (bleu) de la feuille. Touche `T` pour l’afficher/masquer (ON par défaut).
- Une direction s’active au-delà de 10° si elle domine l’autre axe (×1,5) et se relâche sous 6° (hystérésis). Le tap est daté par interpolation entre les deux images, puis la latence caméra est soustraite.
- Déroulement (`GameSession`) : attente feuille → calibration → jeu → fin ou échec, avec écran de résultats. Feuille perdue plus de 0,5 s : pause automatique, rembobinée à la dernière image vue.
- Notes longues : la tête se juge au tap, puis il faut garder l’inclinaison jusqu’à la queue. Tenir trop longtemps est permis ; relâcher tôt se juge avec des fenêtres ×1,5 (Miss au-delà). Un relâchement de moins de 150 ms est pardonné (note grisée). Tête et queue comptent chacune un jugement ; un hold jamais attrapé vaut 2 Miss mais un seul malus de PV.
- Deux modes (touche `H`, qui relance la map) :
  - **Position** (par défaut) : il suffit d’être penché du bon côté quand la note arrive (Perfect). Rester penché valide toutes les notes de ce côté. Arriver dans la direction après la note est jugé sur le retard (fenêtres ci-dessous), au-delà de 200 ms c’est un Miss.
  - **Tap + retour** : il faut entrer dans la direction au bon moment (fenêtres dans les deux sens), puis revenir sous 6° pour pouvoir rejouer la même direction.
- Les notes partent du **bord de l'image** : chaque couloir prolonge l'axe de la feuille dans le plan de la feuille jusqu'à sortir du champ (`viewReach`, `game/lanes.hpp`), puis la note glisse jusqu'au centre, avec des rails pointillés pour la guider. Touche `V` : ancien rendu, départ à 20 mm du bord de la feuille. Dans l'image envoyée au casque, les notes partent du bord de la zone miroir (3 x la feuille).
- Fenêtres osu : Perfect ±50 ms, Great ±100 ms, Good ±150 ms, Bad ±200 ms, Miss au-delà.
- Score 300/200/100/50, combo, accuracy, barre de PV (hit +1/+2, miss −8, échec à 0). Jugements `mania-hit*`, score en chiffres `default-N`.
- La logique (`game.cpp`) est indépendante du rendu ; la map JSON est chargée par `mapLoader.cpp`.

## 12. Continuité des coins (fin des inversions d’axes)

`orderCorners` ancre désormais le repère en **écran** : 0 = coin le plus en haut-gauche de l’image, puis TL, TR, BR, BL dans le sens horaire. L’ancienne règle « arête 0→1 = grand côté » est supprimée ; l’orientation portrait/paysage est l’hypothèse de plus faible erreur de reprojection (`chooseSheetFrame`), choisie une fois puis conservée. `PoseSmoother::orderContinuously` conserve ensuite la même numérotation physique d’une frame à l’autre : parmi les 4 permutations cycliques, il choisit celle qui minimise la distance aux coins de la frame précédente (les miroirs sont exclus : ils inverseraient le sens du contour et la pose). Si l’écart dépasse 40 % de la diagonale, on considère une nouvelle feuille (reset du Kalman).

## 13. Lissage de la pose

Après `estimatePose`, la pose est lissée (`PoseSmoother::smooth`) : EMA sur la translation (τ = 55 ms) et SLERP de quaternion sur la rotation (τ = 48 ms), indépendants du framerate. Cette pose sert au rendu ; le tilt part de la pose brute. Les aberrations sont rejetées : un saut de plus de 300 mm ou de 35° d’un coup est ignoré, on garde la pose précédente (avec resynchronisation après 3 rejets consécutifs pour éviter un deadlock).

Le PnP utilise `cv::SOLVEPNP_IPPE` via `cv::solvePnPGeneric` : c’est un solveur de cible **plane quelconque** (l’A4 297×210 n’est pas un carré). IPPE renvoie jusqu’à deux solutions quasi-miroir ; on garde la plus faible erreur de reprojection. Si les deux sont indiscernables (feuille quasi face caméra), la pose lissée précédente départage : `angle(R, Rprev) + ||Δtvec||/300`. On compare l’angle entre rotations et pas les `rvec` : feuille face caméra la rotation vaut ~180°, où `rvec` saute de +π à −π.

Les intrinsèques sont mises à l’échelle de l’image de travail via `image_width`/`image_height` du YAML. Si ces champs manquent (cas du `input_camera.yaml` du sujet), la résolution de calibration est déduite du point principal (`2 cx × 2 cy`, soit 1280×720 pour le fichier du sujet). Chaque caméra (webcam, DroidCam) a besoin de sa propre calibration : `./calibrate dossier_images sortie.yaml` (RMS attendu < 1 px).

## 14. Quest 3S

L'app Unity `quest/ReVAQuest` envoie la caméra passthrough du casque en MJPEG numéroté (port 8080) ; le PC détecte la feuille et renvoie sa pose au casque (port 8081), qui l'affiche dans le monde. Détails et build : [quest/README.md](quest/README.md).

- `VisionProcessor` lit les URL `http://` avec `reva::MjpegStream` (en-tête `X-Frame-Id`), sinon via FFmpeg. Le numéro d'image suit le `TrackResult` jusqu'à `reva::HeadsetLink::sendPose`.
- Avec la caméra du casque (`auto` ou `--casque`), la vue miroir est désactivée.
- Le casque affiche **exactement le rendu du PC** : la couche jeu de la fenêtre (mêmes sprites, jugements, score, PV, HUD) est redessinée vue de dessus de la feuille dans un FBO (`renderMirror`, zone de 3 x la feuille, ~30 images/s), puis envoyée en PNG (avec transparence) sur la connexion des poses. `ScreenMirrorView.cs` la plaque sur la feuille avec le shader intégré `Sprites/Default` (un shader maison cassait le rendu stéréo du Quest). Toute modification du rendu PC apparaît donc aussi dans le casque.
- Le **son** est joué par le casque : à la connexion, le PC lui envoie la musique de la map et les sons de frappe, puis son horloge (~20 fois par seconde) et un message par frappe ou raté. `HeadsetAudio.cs` cale la musique sur cette horloge (celle qui juge les notes), en compensant la latence de sortie du Quest ; réglage fin : `Extra Offset Ms` dans l'inspecteur. Le son du PC est alors coupé (`--son-pc` pour le garder). Une map sans fichier audio garde son métronome sur le PC.
- Le repère de la feuille côté PC suit l'orientation choisie (paysage 297×210 ou portrait 210×297) : en portrait, l'axe X de la pose envoyée longe le petit côté, alors que `SheetPoseReceiver` suppose X le long du grand côté.

## 15. Validation sur données réelles, scène AR, enregistrement et documentation

- **Image fixe** : `VisionProcessor` reconnaît une image (`.jpg`, `.png`, `.bmp`, `.tif`, `.webp`...) à son extension, la lit avec `cv::imread` et la renvoie à chaque `getFrame()` comme une vidéo immobile à 30 images/s. Toute la chaîne (filtres temporels compris) tourne sans cas particulier.
- **Calibration du sujet** : le `input_camera.yaml` fourni n'a pas `image_width`/`image_height`. K n'était alors pas mise à l'échelle alors que les images sont réduites à 640 px : la pose était fausse d'un facteur 2. La résolution de calibration est maintenant déduite du point principal (test `testCalibrationScale`).
- **Scène AR** (touche `C`) : cube de 100 mm éclairé en Blinn-Phong (shader dédié, normales par face, lumière en repère caméra), contour des arêtes, axes X/Y/Z de 120 mm et cercles aux 4 coins avec un code couleur commun à toutes les vues.
- **Enregistrement vidéo** (touche `E`, `--enregistrer`) : `glReadPixels` du back buffer, retournement vertical, conversion RGB → BGR, redimensionnement (côté max 1280 px, dimensions paires), puis `cv::VideoWriter` à 30 images/s. La vidéo suit le temps réel : une image est dupliquée si le rendu ralentit, sautée s'il dépasse 30 images/s.
- **Exceptions typées** : les `exit(1)` de la vision sont remplacés par des exceptions `reva::Error` (`SourceError`, `CalibrationError`, `MapError`, `GraphicsError`) attrapées dans `main()`, qui affiche le message et renvoie un code de sortie par type.
- **Namespace `reva::config`** : dimensions A4, résolution de travail, croissance de région, suivi, scène AR, enregistrement et valeurs par défaut de la ligne de commande sont regroupés dans `include/config.hpp`.
- **Outil `reva_bench`** et **protocole de test** : voir [docs/tests.md](docs/tests.md).
- **Doxygen** : `Doxyfile` à la racine, cible CMake `doc`, en-têtes commentés au format Doxygen (`///`, `///<`, `@file`).

![Scène AR sur l'image du sujet](docs/ar_image_sujet.png)


## 16. Collecte de données pour l'IA (futur mode 2 joueurs)

Objectif : un mode à deux joueurs (deux casques, casque + webcam, deux webcams, ou joueur 2
contrôlé par une IA locale, sans réseau). Première brique : enregistrer des parties humaines
pour entraîner la politique de l'IA (imitation du tilt).

Lancer une ou plusieurs parties avec `--donnees data/sessions` ; à chaque passage en phase
de jeu, un nouveau dossier est créé, et il est refermé à la fin, à l'échec ou au redémarrage :

```
data/sessions/session_20261208-143012_000/
  meta.json    map, mode, latence, liste complète des notes (s)
  frames.csv   une ligne par image rendue : observation + action du joueur
  events.csv   une ligne par jugement de note (le « score de note »)
  result.json  score, précision, combo, PV, compte des jugements, erreur moyenne
```

`frames.csv` contient l'horloge (`t`, `song_t`), la phase, l'état de détection et la
**pose de tilt** (`tilt_right`, `tilt_up` en degrés, magnitude, angle, `active_dir`), les
**statistiques de jeu** (score, combo, PV, précision, compte par jugement, dernier
jugement), puis les `LOOKAHEAD` prochaines notes (`nI_dt` relatif au temps musical,
`nI_dir`, `nI_hold`). C'est directement l'observation (notes à venir + état) et l'action
humaine (tilt) pour de l'apprentissage par imitation.

`events.csv` : `song_t,note,dir,judgement,error_ms,tail` (`judgement` : 0=Perfect,
1=Great, 2=Good, 3=Bad, 4=Miss ; `error_ms` négatif = en avance ; `tail` = queue d'un hold).
La logique du jeu étant pure (`RhythmGame`), elle peut aussi être rejouée hors rendu pour un
entraînement par simulation/RL à grande vitesse sur une seule machine.

Le détail des étapes restantes (entraînement, inférence C++, mode 2 joueurs, performance) est
dans [docs/ia-roadmap.md](docs/ia-roadmap.md).

# Chantiers actuels

- Calibrer la webcam et DroidCam séparément, puis régler la latence en conditions réelles.
- Composer une vraie map sur un morceau.
- Entrée tactile : taper les flèches en touchant la feuille (au lieu de l’inclinaison/clavier).
- Compléter le protocole de test ([docs/tests.md](docs/tests.md)) avec nos vidéos et la webcam (T5 à T7).
- IA joueur 2 : entraîner une politique sur les parties enregistrées (`--donnees`), puis mode à deux joueurs local.


