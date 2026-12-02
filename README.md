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

Par défaut : `../b.mp4` et `../input_camera.yaml`. `q` ou `Échap` pour quitter, `Espace` pour mettre en pause.

# Journal

## 1. Trouver la feuille (`findPaperSheet`)

On passe l'image en noir et blanc, puis on garde seulement les zones très claires (seuil à 180). MSER repère les grandes zones claires (entre 40 000 et 500 000 pixels) et on prend la plus grosse. Le rectangle vert, c'est la boîte autour de cette zone. Ce qu'il y a dans la boîte est affiché dans la fenêtre `mask`.

![Rectangle vert et masque](images/Detection.png)

Le masque n'est pas toujours propre : ici il a des trous à cause de l'ombre.

![Masque avec des trous](images/Problemes.png)

## 2. Trouver les 4 coins (`main.cpp`, `orderCorners`)

On prend le plus grand contour du masque et on le simplifie (`approxPolyDP`) jusqu'à n'avoir que 4 points. Ensuite on numérote les coins de 0 à 3 : le 0 est en haut à gauche, et le côté 0→1 est un grand côté de la feuille.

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

Nous avons commencé à segmenter le projet en plusieurs classes afin de séparer les fonctionnalités et de rendre le code plus lisible et plus facile à déboguer.


# Chantiers actuels

- Architecture : bien ranger le code et préparer l'extension du projet vers OpenGL.
- Moteur de jeu :
   - Physique, detection de l'inclinaison
   - Gestion des maps et des musiques
   - systeme de point et de pv
   - affichage (jeu,ui,etc...)
- Lissage : Limiter les tremblements
- Retour dans le casque 
- Passthrough : Voir le jeu superposé a la réalité


