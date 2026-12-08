# Feuille de route IA et mode 2 joueurs

Objectif final : mode multijoueurs local à 2 joueurs (deux casques, 1 casque + 1 webcam,
2 webcams, ou joueur 2 piloté par une IA), tout sur une seule machine, sans réseau pour
l'IA. L'IA est entraînée sur des parties du jeu (pas un modèle générique).

État actuel (fait) :

- `RhythmGame` émet un flux de jugements (`NoteEvent`, `takeNoteEvents()`), sans impact sur
  la logique existante ; tests unitaires dans `tests/tests.cpp` (`testNoteEvents`).
- `DatasetRecorder` (`include/game/dataset.hpp`, `src/game/dataset.cpp`) enregistre une
  partie par dossier : `meta.json`, `frames.csv`, `events.csv`, `result.json`.
- Option `--donnees dir` (alias `--dataset`), démarrage/arrêt automatique par phase de jeu.
- Build complet et `reva_tests` non rejoués dans l'environnement de dev (pas d'OpenCV/CMake) :
  à valider.

## Phase 1 — Valider la collecte

- [ ] Compiler (`nix develop`, `cmake -S . -B build -G Ninja && cmake --build build`).
- [ ] Lancer `./reva_tests` (dont `testNoteEvents`).
- [ ] Enregistrer plusieurs vraies parties dans les 2 modes (Position et Tap), avec et sans
      holds, et vérifier `meta.json` / `frames.csv` / `events.csv` / `result.json`.
- [ ] Vérifier la cohérence : `song_t` continu, `judged` = somme des `events`, dernier
      jugement == dernière ligne de `events.csv`, `result.json` == état final.
- [ ] Vérifier le coût : aucun impact visible sur les FPS (panneau touche `F`).
- [ ] Décider du volume cible (ex. 30–60 min de jeu, plusieurs joueurs/maps) et des maps
      d'entraînement / de validation (split par partie, jamais par frame).
- [ ] Vérifier que les dossiers `data/**` restent hors git.

## Phase 2 — Outillage données

- [ ] Script de chargement/agrégation (Python) : lit les sessions, filtre les frames hors
      `Play`/pause et les frames sans feuille, concatène `frames.csv` + `events.csv`.
- [ ] Statistiques : durée, frames/s, distribution des jugements, erreur de timing, taux de
      Miss, couverture des directions, nombre de holds.
- [ ] Nettoyage : retirer les frames `found=0`/non calibrées, gérer les pauses et les
      redémarrages, dédupliquer les frames si le rendu dépasse 60 Hz.
- [ ] Construction des échantillons : fenêtre temporelle (ex. 0,5–1 s de tilt) + notes à
      venir (`nI_dt/dir/hold`) + état (score, combo, PV) → cible d'action.
- [ ] Split train/validation/test par session, normalisation (angles, temps) sauvegardée.

## Phase 3 — Entraînement de l'IA

- [ ] Choisir l'approche (recommandé : imitation du tilt humain, puis affinage éventuel par
      simulation) :
  - imitation : prédire le tilt continu (`right`, `up`) ou la direction active ;
  - RL / simulation : rejouer `RhythmGame` sans rendu, très rapidement, pour optimiser le
    score (la logique de jeu est déjà pure et testable).
- [ ] Choisir la sortie : tilt continu (2 valeurs) ou action discrète (5 états : neutre +
      4 directions) ; vérifier la compatibilité avec `TiltDetector`/`GameSession`.
- [ ] Modèle léger (MLP ou petit récurrent) et boucle d'entraînement hors ligne.
- [ ] Évaluation : score, précision, distribution Perfect/Great/Good/Bad/Miss, erreur de
      timing, taux de holds tenus, comparaison à l'humain et à une baseline « parfaite ».
- [ ] Export des poids dans un format simple (binaire/`npz`/header C++) + versionnage.
- [ ] (Si RL) définir récompense (score, précision, pénalité de Miss) et curriculum de maps.

## Phase 4 — Inférence C++ locale

- [ ] Runtime d'inférence minimal (pas de dépendance lourde, pas de réseau), < 1 ms/image.
- [ ] Charger le modèle une fois au démarrage ; zéro allocation par frame (buffers réutilisés).
- [ ] Ajouter une source d'entrée IA dans `GameSession` (aujourd'hui `Source {Tilt, Keyboard}`)
      pour injecter taps/relâchements et/ou tilt continu, en respectant la latence.
- [ ] Brancher dans `src/main.cpp` : produire l'observation depuis `RhythmGame::notes()` +
      `TiltDetector`, calculer l'action, la router vers la session du joueur 2.
- [ ] Option CLI : `--ia-modele fichier`, `--joueur2 ia` ; mode debug (afficher l'action IA).
- [ ] Tests : rejeu d'une session enregistrée, déterminisme, latence, absence de fuite.

## Phase 5 — Architecture 2 joueurs

- [ ] Décider la disposition : 2 feuilles séparées ou feuille partagée ; 2 fenêtres, écran
      scindé, ou 2 rendus casque.
- [ ] Séparer l'état par joueur : un `RhythmGame`/`GameSession` par joueur (scores, PV,
      combo, jugements, holds indépendants) ; ne pas réutiliser l'état global actuel.
- [ ] Deux sources de vision : deux `VisionProcessor` + deux `TrackingThread` (webcam 1,
      webcam 2 ou caméra de chaque casque), deux calibrations caméra distinctes.
- [ ] Inputs : 2 casques, casque + webcam, 2 webcams, et P2 = IA (mêmes interfaces).
- [ ] Rendu : HUD/résultats par joueur, sprites/notes par feuille, mirror casque par joueur.
- [ ] Audio : musique commune, hitsounds par joueur ; éviter le doublon de musique.
- [ ] Latence, calibration du neutre et perte de feuille réglables par joueur.
- [ ] Gestion pause/reprise/restart/échec par joueur sans bloquer l'autre.

## Phase 6 — Performance et robustesse

- [ ] Budget : vision x2 + rendu x2 + IA < 1 ms, viser la cadence cible (ex. 60 i/s).
- [ ] Mesurer avec le panneau FPS (touche `F`), ajouter compteurs vision/IA par joueur.
- [ ] Réduire les copies (`TrackResult`, `frames.csv`, textures), bufferiser les logs.
- [ ] Threads : capture/vision/IA sans bloquer le rendu ; pas de data race.
- [ ] Robustesse : feuille perdue, hold en cours, pause, mauvais mode, caméra débranchée.

## Phase 7 — Intégration et documentation

- [ ] CLI : `--joueur2 ia|webcam|casque`, `--donnees`, `--ia-modele`, aide à jour.
- [ ] `README` : utilisation 2 joueurs, formats de données, modèle et performances.
- [ ] `docs/tests.md` : protocole 2 joueurs et scénarios IA.
- [ ] Doxygen des nouveaux modules (dataset, IA, multi-joueurs).
- [ ] Exemple reproductible : enregistrer → entraîner → lancer P1 vs IA.

## Décisions ouvertes

- Sortie IA continue (tilt) vs discrète (directions) et mode de jeu associé (Position/Tap).
- Imitation seule ou imitation + RL par simulation.
- Feuille partagée ou deux feuilles ; deux fenêtres ou écran scindé.
- Volume et diversité des données ; critère d'acceptation de l'IA (score/précision).
