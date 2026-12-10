# App Quest 3 : réalité augmentée sur la feuille

Dans le casque, on voit la réalité (passthrough). La 3D est dessinée par le casque
et posée sur la feuille A4 que l'on déplace. La détection de la feuille reste sur le PC,
avec OpenCV.

```
 Quest 3 / 3S                                          PC (CoursOpenCv)
 ┌───────────────────────────────┐  image + n° :8080  ┌──────────────────────────┐
 │ QuestCameraStreamer           │ ─────────────────▶ │ reva::MjpegStream        │
 │  caméra passthrough → MJPEG   │                    │ détection de la feuille  │
 │  retient la pose de la caméra │  calib.yaml :8080  │ solvePnP → pose (R, t)   │
 │  pour chaque n° d'image       │ ─────────────────▶ │                          │
 │                               │  n° + pose  :8081  │                          │
 │ SheetPoseReceiver             │ ◀───────────────── │ reva::HeadsetLink        │
 │  pose caméra(n°) × pose feuille → objet "Sheet" dans le monde                 │
 └───────────────────────────────┘                    └──────────────────────────┘
```

Le casque mémorise **où était sa caméra** au moment de chaque image envoyée.
Quand le PC renvoie la pose de la feuille pour l'image n°N, le casque la combine avec
la pose de la caméra au moment de l'image N. Conséquence : la 3D reste accrochée à
la feuille quand on tourne la tête. Seul le déplacement de la feuille elle-même subit
la latence réseau.

La calibration n'est plus à faire : Android donne la matrice K et la position exacte
de chaque caméra sur le casque. Le PC récupère K via `http://…:8080/calib.yaml`.

## Contenu

| Fichier | Rôle |
|---|---|
| [`build.sh`](build.sh) | Configure, compile, installe et lance l'app, puis relie les ports |
| `ReVAQuest/` | Projet Unity 6000.6 (OpenXR + Meta Quest + passthrough AR Foundation) |
| `ReVAQuest/Assets/ReVA/Scripts/QuestCameraStreamer.cs` | Caméra → MJPEG numéroté, calibration, pose de la caméra par image |
| `ReVAQuest/Assets/ReVA/Scripts/SheetPoseReceiver.cs` | Pose reçue du PC → objet `Sheet` dans le monde |
| `ReVAQuest/Assets/ReVA/Editor/ReVAProjectSetup.cs` | Réglages Quest, création de la scène et build (menu **ReVA**) |
| `ReVAQuest/Assets/ReVA/Editor/ReVAManifestPermissions.cs` | Ajoute les permissions caméra/réseau au manifest |

## Prérequis

- Quest 3 ou 3S, Horizon OS v74 ou plus récent (Passthrough Camera API).
- [Mode développeur](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/) activé.
- Unity **6000.6.6f1** avec le module *Android Build Support* (le SDK et `adb` sont fournis avec).
  Pour une autre version, changer `UNITY_VERSION` dans `build.sh`.

## Lancer (casque branché en USB)

Toutes les commandes se tapent dans un terminal MSYS2 UCRT64, depuis la racine du dépôt.

**1. Autoriser le PC** (une seule fois) : brancher le casque, le mettre, et
accepter *« Autoriser le débogage USB »* en cochant *« Toujours autoriser »*.

**2. Construire et installer l'app.** Ça prend environ 5 minutes la première fois.
L'éditeur Unity ne doit pas avoir le projet ouvert pendant ce temps.

```bash
quest/build.sh
```

Une fois l'APK construit, `quest/build.sh install` suffit pour le réinstaller.

**3. Mettre le casque.** On voit la pièce (passthrough) et un texte avec l'état
des connexions. Pour vérifier la caméra, ouvrir **http://127.0.0.1:8080/** dans un
navigateur du PC.

**4. Lancer la détection sur le PC :**

```bash
cd build-win
./CoursOpenCv.exe http://127.0.0.1:8080/ auto --casque 127.0.0.1
```

- `auto` : la calibration est demandée au casque et enregistrée dans `quest_camera.yaml`.
- `--casque` : adresse de l'app Quest qui reçoit la pose (port 8081 par défaut). La map et
  la latence restent les 3ᵉ et 4ᵉ arguments (voir le README principal).
- Avec la caméra du casque, la vue miroir du jeu est désactivée : l'image est vue à la
  première personne et la pose envoyée est celle de la vraie caméra.
- La console affiche `Casque connecte (127.0.0.1:8081)`.
- Dès que la feuille est détectée, le texte disparaît et un cube bleu apparaît sur la
  feuille, entouré d'un cadre jaune qui doit coïncider avec les bords de la vraie feuille.
- La fenêtre du jeu sur le PC continue d'afficher la détection ; `D` ouvre les fenêtres de debug OpenCV.

> Après avoir débranché le câble, refaire `quest/build.sh forward` pour relier les ports.

### En Wi-Fi, sans câble

PC et casque sur le même réseau. Utiliser l'IP affichée dans le casque :

```bash
./CoursOpenCv.exe http://192.168.1.42:8080/ auto --casque 192.168.1.42
```

## Le jeu dans le casque

Dès que le PC est connecté (`--casque`), il envoie aussi l'image de son jeu, telle que sa
fenêtre la dessine (même skin, mêmes jugements, score, PV et messages), vue de dessus de
la feuille. `ScreenMirrorView` (ajouté tout seul sous `Sheet/Content` s'il n'est pas dans
la scène) la plaque sur la feuille ; le cube et le contour d'exemple disparaissent. Les
fonds sont transparents : on voit la vraie feuille à travers.

Le son passe aussi par le casque (`HeadsetAudio`, ajouté sur l'objet ReVA) : musique de
la map et sons de frappe, calés sur l'horloge du PC. Si la musique paraît décalée par
rapport aux notes, régler *Extra Offset Ms* (positif = musique plus tôt).

**Mode VR** (touche `B` ou option `--vr` côté PC) : le PC envoie `V 1`, et le casque
remplace le passthrough par la skybox `assets/skybox.png` (croix 4x3), fixe dans le monde
quand on tourne la tête. La vraie feuille n'étant plus visible, le PC la dessine en blanc
sous les notes dans l'image du jeu. `V 0` (ou la déconnexion du PC) ramène le passthrough.
La skybox est copiée dans `Assets/ReVA/Resources/` et importée en cubemap à chaque build
(`ReVAProjectSetup.ImportSkybox`, menu **ReVA > 3**) : il faut donc reconstruire l'APK.

**Manettes → menu du PC** : `SheetPoseReceiver` lit les manettes (OpenXR, profil Oculus
Touch) et renvoie chaque appui au PC sur la même connexion (`K U`, `K D`, `K L`, `K R`,
`K E`, `K B`, `K M`). Le PC s'en sert dans son menu : stick haut/bas pour choisir, `A`/`X`
ou la gâchette pour valider, `B`/`Y` pour revenir, bouton menu de la manette gauche pour
revenir au menu en jeu. La case *Send Controller Buttons* de l'objet ReVA désactive cet
envoi. Il faut reconstruire l'APK pour en profiter.

## Ajouter la 3D du jeu

Ouvrir `quest/ReVAQuest` dans Unity Hub (*Add → Add project from disk*), scène
`Assets/Scenes/ReVA.unity`. Tout ce qui est placé sous **Sheet → Content** suit la feuille :

- origine au centre de la feuille, unités en mètres ;
- **X** le long du grand côté, **Y** vers le haut (normale de la feuille), **Z** le long du petit côté ;
- la feuille fait 0,297 × 0,210 m ; le cube d'exemple fait 10 cm.

`Sheet` est masqué quand la feuille n'est plus détectée.

> Le menu **ReVA → 1. Configurer le projet** recrée la scène depuis zéro et efface
> ce qui a été ajouté à la main. Après avoir modifié la scène, utiliser seulement
> **ReVA → 2. Construire l'APK** (ou `quest/build.sh install` après un build depuis l'éditeur).

## Réglages (objet ReVA de la scène)

**Quest Camera Streamer**
- *Eye* : caméra passthrough gauche (par défaut) ou droite. Elle est reconnue
  d'après sa position sur le casque : le Quest expose aussi une caméra « avatar »
  virtuelle qu'il ne faut pas prendre.
- *Width/Height* : 1280×960 (les caméras du Quest 3 ne proposent que 1280×960,
  1280×1280 et 1728×1728). Le PC réduit ensuite l'image à 640 px de grand côté, soit 640×480 (`maxWorkingSide`)
  et met K à l'échelle automatiquement.
- *Capture Latency* : retard de la caméra (0,03 s par défaut). Si la 3D **glisse
  quand on tourne la tête** puis revient en place, augmenter cette valeur par pas de 0,01 s.
- *Flip Vertical* : si l'image arrive à l'envers sur le PC.

**Sheet Pose Receiver**
- *Smoothing* : lissage de la pose (0,5 par défaut). Plus c'est haut, plus c'est
  stable mais en retard.
- *Hide After* : délai avant de masquer la 3D quand la feuille est perdue.

## Problèmes connus

- **Le navigateur n'affiche rien sur :8080** : l'app n'est pas au premier plan
  (casque en veille ou retiré), ou les ports ne sont pas reliés (`quest/build.sh forward`).
  Logs : `adb logcat -s Unity | grep ReVA`.
- **`Calibration auto impossible`** : la caméra du casque n'a pas encore démarré.
  Mettre le casque et relancer.
- **La 3D est décalée verticalement d'un angle constant** (environ 10°, soit 8 cm à 45 cm) :
  cocher *Invert Lens Rotation*. Les logs indiquent l'inclinaison retenue :
  `Caméra 50 sur le casque : pos (-0.033, -0.013, 0.075) m, regarde 5.5° vers le bas`.
- **Le cadre jaune est un peu plus grand ou plus petit que la feuille** : la feuille
  n'est pas un A4, ou la détection des coins est imprécise (à voir dans la fenêtre PC).
- **La 3D flotte en retard quand on bouge la feuille** : c'est la latence réseau et
  traitement (environ 100 ms). Baisser *Smoothing* pour réduire le retard ajouté par le lissage.
