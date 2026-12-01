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
./CoursOpenCv [video] [camera.yaml]
```

Par défaut : webcam (`0`) et `../input_camera.yaml`. Dans la fenêtre OpenGL : `q` ou `Échap` pour quitter, `Espace` pour mettre en pause, `p` pour le passthrough, `T` pour le plan de référence du tilt, `R` pour recommencer la partie ; flèches du clavier pour l'input debug.

**Vue miroir** : la caméra est face au joueur (axe optique horizontal) et l'image est renvoyée comme dans un miroir : le côté droit du joueur apparaît à droite de l'écran. Le flip est appliqué à la source (`VisionProcessor::getFrame`), et les intrinsèques sont adaptées automatiquement dans `loadCameraParams` : `cx' = W - cx` et `p2' = -p2` (distorsion radiale `k1,k2,k3` et `p1` inchangés). Détection, pose, tilt, fond OpenGL et fenêtres de debug travaillent donc sur la même vue miroir. Le tilt est mesuré par rapport à l'axe optique de la caméra (pas la gravité) : si la webcam est inclinée, les directions tournent avec elle. Si la sensation gauche/droite reste inversée selon le geste réel, inverser `TILT_SIGN_X` / `TILT_SIGN_Y` en tête de `src/pose/tilt.cpp`.

Le jeu se lance avec la map `../assets/maps/demo.json` (120 bpm). Une autre map se passe en éditant `main.cpp` ou le JSON : `{"approach_s": 1.5, "notes": [{"t": 500, "dir": 2}, ...]}` (t = ms, dir : 0=up 1=down 2=left 3=right).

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
| `pose/tilt.*` | `TiltDetector` : inclinaison de la feuille (angles, directions actives, taps) |
| `game/game.*` | `RhythmGame` : logique du jeu (notes, jugement, score, HP) — sans OpenGL |
| `game/mapLoader.*` | maps JSON + générateur `genMap` |
| `rendering/renderer.hpp` | API OpenGL : fenêtre, passthrough, sprites, commandes clavier |
| `rendering/glCube.cpp` | rendu OpenGL : passthrough, feuille 3D et sprites du jeu |

## 10. Passthrough vidéo

La fenêtre OpenGL affiche en fond l'image de la caméra (quad plein écran texturé, upload `glTexSubImage2D` par frame), puis la feuille (quad blanc) et le jeu par-dessus : le jeu est superposé à la réalité. Touche `p` pour activer/désactiver (gérée par GLFW, comme toutes les touches du jeu).

![passthrough](images/LeDebutDeLa3d.png)

## 11. Jeu de rythme 1K à inclinaison

Une seule flèche au centre de la feuille s’oriente en continu selon l’inclinaison : c’est le feedback visuel permanent. Les notes-flèches (`Arrow-note`) arrivent des 4 bords de la feuille et voyagent vers le centre ; leur direction est le côté d’où elles viennent, donc la direction dans laquelle il faut pencher la feuille. L’input principal est l’inclinaison ; le clavier (flèches) reste disponible en debug.

- Inclinaison : `TiltDetector` calcule `tiltRight = -asin(ex.z)` et `tiltUp = +asin(ey.z)` à partir de la rotation lissée. La feuille est tenue face à la caméra : pencher = repousser un bord, qui s’éloigne de la caméra. Vue miroir : le bord droit à l’écran = le bord droit du joueur. Les signes sont réglables via `TILT_SIGN_X` / `TILT_SIGN_Y` en tête de `src/pose/tilt.cpp` (actuellement −1 et +1) ; la fenêtre de debug affiche `tilt right=… up=…` pour les vérifier et les inverser si la sensation est contraire au test réel.
- Repère : `orderCorners` ancre en repère **écran** (0 = TL, 1 = TR, 2 = BR, 3 = BL de l’image). Les dimensions objet suivent l’orientation affichée : paysage 297×210, portrait 210×297. L’axe local Y pointe donc vers le haut de l’écran, et les spawns des notes suivent les bords réels de la feuille.
- Plan de référence du tilt : dans la fenêtre OpenGL, un quad semi-transparent perpendiculaire à l’axe optique est centré sur la feuille, avec les axes X (rouge), Y (vert) et Z (bleu) de la feuille. Touche `T` pour l’afficher/masquer (ON par défaut).
- Une direction est active au-delà de 10° et si elle domine l’autre axe (×1,5), pour éviter les diagonales ambiguës. Un tap est émis sur le front montant, fusionné avec les taps clavier.
- Approche 1,5 s, fenêtres osu : Perfect ±50 ms, Great ±100 ms, Good ±150 ms, Bad ±200 ms, Miss au-delà.
- Score 300/200/100/50, combo, accuracy, barre de PV (hit +1/+2, miss −8, échec à 0). Jugements `mania-hit*`, score en chiffres `default-N`.
- La logique (`game.cpp`) est indépendante du rendu ; la map JSON est chargée par `mapLoader.cpp`.

## 12. Continuité des coins (fin des inversions d’axes)

`orderCorners` ancre désormais le repère en **écran** : 0 = coin le plus en haut-gauche de l’image, puis TL, TR, BR, BL dans le sens horaire. L’ancienne règle « arête 0→1 = grand côté » est supprimée ; l’orientation portrait/paysage est déduite des longueurs d’arêtes image et passée aux points objet (`estimatePose`). `PoseSmoother::orderContinuously` conserve ensuite la même numérotation physique d’une frame à l’autre : parmi les 4 permutations cycliques, il choisit celle qui minimise la distance aux coins de la frame précédente (les miroirs sont exclus : ils inverseraient le sens du contour et la pose). Si l’écart dépasse 40 % de la diagonale, on considère une nouvelle feuille (reset du Kalman).

## 13. Lissage de la pose

Après `estimatePose`, la pose est lissée (`PoseSmoother::smooth`) : EMA sur la translation (α = 0,45) et SLERP de quaternion sur la rotation (α = 0,5). Les aberrations sont rejetées : un saut de plus de 300 mm ou de 35° d’un coup est ignoré, on garde la pose précédente (avec resynchronisation après 5 rejets consécutifs pour éviter un deadlock).

Le PnP utilise `cv::SOLVEPNP_IPPE` via `cv::solvePnPGeneric` : c’est un solveur de cible **plane quelconque** (l’A4 297×210 n’est pas un carré). IPPE renvoie jusqu’à deux solutions quasi-miroir ; quand une pose lissée précédente existe, on garde la solution qui minimise `||Δrvec|| + ||Δtvec||/300`, sinon la plus faible erreur de reprojection.

## 14. Quest 3S

Le jeu tourne dans le casque via streaming PC → Quest (WiVRn ou ALVR, tous deux dans nixpkgs) : la fenêtre du jeu est affichée comme écran virtuel dans le casque. Un port OpenXR natif (passthrough du casque + rendu 3D) est un chantier à part.


# Chantiers actuels

- Musique : synchroniser la map sur un fichier audio (pas de lib audio encore intégrée).
- Réglage fin des axes/signes d’inclinaison après test en conditions réelles.
- Entrée tactile : taper les flèches en touchant la feuille (au lieu de l’inclinaison/clavier).
- Port OpenXR natif pour la Quest 3S (vraie RA avec passthrough du casque).
- Retour dans le casque (déjà possible via WiVRn en mode écran virtuel).


