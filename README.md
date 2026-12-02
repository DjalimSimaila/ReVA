# Installation

```bash
# Créer le dossier de build
mkdir build && cd build

# Configurer avec CMake
cmake ..

# Compiler
make
```

# Utilisation

```bash
./CoursOpenCv [source] [camera.yaml] [map.json] [latence_ms] [--casque ip[:port]] [--son-pc]
```

`source` : numéro de caméra (`0`), périphérique (`/dev/video9` pour DroidCam), fichier vidéo ou URL (caméra du Quest `http://127.0.0.1:8080/`, flux DroidCam...). `camera.yaml` peut valoir `auto` pour récupérer la calibration du casque ; `--casque` envoie la pose de la feuille à l'app Quest (voir [quest/README.md](quest/README.md)). Par défaut : `0`, `../input_camera.yaml`, `../assets/maps/digital-screen/map.json`, 60 ms.

| Touche | Action |
|---|---|
| `Échap` | quitter |
| `Espace` | pause / reprise (avec décompte) |
| `R` | recommencer |
| `H` | changer de mode (position / tap + retour), relance la map |
| `N` | nouveau neutre (tenir la feuille immobile) |
| `X` / `Y` | inverser l’axe gauche-droite / haut-bas |
| `PageUp` / `PageDown` | latence compensée ±5 ms |
| `Début` / `Fin` (ou `+` / `-` du pavé) | notes visibles plus tôt / plus tard (approche ±0,25 s, 2,5 s par défaut) |
| `V` | notes depuis les bords de l'image / depuis le bord de la feuille |
| `F12` | capture de la fenêtre (`capture_NNN.png`) |
| `P` / `T` | passthrough / plan de référence du tilt |
| `D` | fenêtres de debug OpenCV |
| flèches | taps clavier (debug) |

Tests (ni caméra ni fenêtre) : `./reva_tests`.

**Vue miroir** : la caméra est face au joueur (axe optique horizontal) et l'image est renvoyée comme dans un miroir : le côté droit du joueur apparaît à droite de l'écran. Le flip est appliqué à la source (`VisionProcessor::getFrame`), et les intrinsèques sont adaptées automatiquement dans `loadCameraParams` : `cx' = W - cx` et `p2' = -p2` (distorsion radiale `k1,k2,k3` et `p1` inchangés). Détection, pose, tilt, fond OpenGL et fenêtres de debug travaillent donc sur la même vue miroir. Le tilt est mesuré par rapport à l'axe optique de la caméra (pas la gravité) : si la webcam est inclinée, les directions tournent avec elle. Si un axe paraît inversé selon le geste réel : touches `X` / `Y`.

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

![Coins numérotés de 0 à 3](<images/Approx Poly.png>)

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
<video src="https://github.com/DjalimSimaila/ReVA/raw/main/images/kalman.mp4" controls muted loop width="640"></video>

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
| `audio/audio.*` | musique, métronome et sons (miniaudio) |
| `game/mapLoader.*` | maps JSON + générateur `genMap` |
| `rendering/renderer.hpp` | API OpenGL : fenêtre, passthrough, sprites, commandes clavier |
| `rendering/glCube.cpp` | rendu OpenGL : passthrough, feuille 3D et sprites du jeu |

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

Les intrinsèques sont mises à l’échelle de l’image de travail via `image_width`/`image_height` du YAML. Chaque caméra (webcam, DroidCam) a besoin de sa propre calibration : `./calibrate dossier_images sortie.yaml` (RMS attendu < 1 px).

## 14. Quest 3S

L'app Unity `quest/ReVAQuest` envoie la caméra passthrough du casque en MJPEG numéroté (port 8080) ; le PC détecte la feuille et renvoie sa pose au casque (port 8081), qui l'affiche dans le monde. Détails et build : [quest/README.md](quest/README.md).

- `VisionProcessor` lit les URL `http://` avec `reva::MjpegStream` (en-tête `X-Frame-Id`), sinon via FFmpeg. Le numéro d'image suit le `TrackResult` jusqu'à `reva::HeadsetLink::sendPose`.
- Avec la caméra du casque (`auto` ou `--casque`), la vue miroir est désactivée.
- Le casque affiche **exactement le rendu du PC** : la couche jeu de la fenêtre (mêmes sprites, jugements, score, PV, HUD) est redessinée vue de dessus de la feuille dans un FBO (`renderMirror`, zone de 3 x la feuille, ~30 images/s), puis envoyée en PNG (avec transparence) sur la connexion des poses. `ScreenMirrorView.cs` la plaque sur la feuille avec le shader intégré `Sprites/Default` (un shader maison cassait le rendu stéréo du Quest). Toute modification du rendu PC apparaît donc aussi dans le casque.
- Le **son** est joué par le casque : à la connexion, le PC lui envoie la musique de la map et les sons de frappe, puis son horloge (~20 fois par seconde) et un message par frappe ou raté. `HeadsetAudio.cs` cale la musique sur cette horloge (celle qui juge les notes), en compensant la latence de sortie du Quest ; réglage fin : `Extra Offset Ms` dans l'inspecteur. Le son du PC est alors coupé (`--son-pc` pour le garder). Une map sans fichier audio garde son métronome sur le PC.
- Le repère de la feuille côté PC suit l'orientation choisie (paysage 297×210 ou portrait 210×297) : en portrait, l'axe X de la pose envoyée longe le petit côté, alors que `SheetPoseReceiver` suppose X le long du grand côté.


# Chantiers actuels

- Calibrer la webcam et DroidCam séparément, puis régler la latence en conditions réelles.
- Composer une vraie map sur un morceau.
- Entrée tactile : taper les flèches en touchant la feuille (au lieu de l’inclinaison/clavier).
- Afficher le jeu (notes, flèche) dans le casque, pas seulement la pose de la feuille.


