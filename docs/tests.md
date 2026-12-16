# Protocole de test

Deux niveaux : tests unitaires (logique pure) et validation de la chaîne de suivi sur données réelles.

## Tests unitaires

```bash
cd build && ./reva_tests      # ni caméra ni fenêtre : tilt, pose, horloge, partie, duel, catalogue de maps
```

## Validation sur données réelles (`reva_bench`)

`reva_bench` fait tourner la chaîne de suivi seule (sans fenêtre OpenGL) et affiche :
taux de détection, part de poses fiables (reprojection < 5 px), pertes de suivi, erreur de
reprojection (moyenne, médiane, max), temps de traitement et stabilité de la pose.

```bash
./reva_bench ../data/input.jpg ../data/input_camera.yaml --sortie resultat.png     # image fixe
./reva_bench ../data/input.mp4 ../data/input_camera.yaml --sortie resultat.avi     # vidéo
./reva_bench 0 ../input_camera.yaml --afficher --images 600                        # webcam en direct
```

### Captures

| Source | Résultat |
|---|---|
| Image du sujet (bench) | ![bench image](bench_image_sujet.png) |
| Image du sujet (scène AR) | ![scène AR](ar_image_sujet.png) |
| Vidéo du sujet | ![bench vidéo sujet](bench_video_sujet.png) |
| Vidéo perso | ![bench vidéo perso](bench_video_perso.png) |

## Reste à faire

Tests T5 à T7 : nos vidéos et la webcam. Les chiffres mesurés sont à reporter ici après
chaque série de mesures.
