/**
 * @file dataset.hpp
 * @brief Enregistrement des parties (tilt, état du jeu, notes, jugements) pour l'IA.
 *
 * Une partie = un dossier sous le dossier racine :
 *   session_<horodatage>_<n>/
 *     meta.json    configuration, map et liste complète des notes
 *     frames.csv   une ligne par image rendue (observation + action du joueur)
 *     events.csv   une ligne par jugement de note (score de note)
 *     result.json  bilan de la partie
 *
 * Le format est volontairement simple (CSV + JSON) : lisible à l'œil, chargé en une
 * ligne par pandas/csv en Python, et sans coût mesurable à 30-60 images/s.
 */
#ifndef DATASET_HPP
#define DATASET_HPP

#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "game/game.hpp"

namespace reva {

  struct Beatmap;

  /// Observation et action d'une image, fournies par la boucle principale.
  /// L'action du joueur est le tilt courant (angles continus) et la direction active.
  struct FrameSample {
    double now = 0.0;         ///< horloge monotone au moment du rendu (s)
    double songTime = 0.0;    ///< temps musical de la map (s, négatif avant le départ)
    int phase = 0;            ///< GameSession::Phase
    long frameId = -1;        ///< numéro de l'image source (casque : X-Frame-Id)
    double captureTime = 0.0; ///< horodatage de capture de la dernière pose (s)
    bool found = false;
    bool calibrated = false;
    double tiltRight = 0.0;   ///< inclinaison droite (deg, relatif au neutre)
    double tiltUp = 0.0;      ///< inclinaison haut (deg)
    double tiltMagnitude = 0.0;
    double tiltAngle = 0.0;   ///< orientation continue (deg, 0=haut, 90=droite)
    int activeDir = -1;       ///< direction active du TiltDetector (-1 : aucune)
  };

  /// Écrit les données d'entraînement d'une partie dans son propre dossier.
  /// Inactif (toutes les opérations ne font rien) si la racine est vide.
  class DatasetRecorder {
    public:
      static constexpr int LOOKAHEAD = 8;  ///< notes futures écrites dans frames.csv

      explicit DatasetRecorder(std::string root) : root_(std::move(root)) {}
      ~DatasetRecorder();

      bool enabled() const { return !root_.empty() && !failed_; }
      bool recording() const { return frames_.is_open(); }
      const std::string& directory() const { return dir_; }

      /// Ouvre un nouveau dossier et écrit meta.json. Faux si l'écriture échoue.
      bool begin(const Beatmap& map, const std::string& mapPath,
                 const RhythmGame& game, int latencyMs);

      /// Ajoute une ligne à frames.csv (observation + action).
      void writeFrame(const FrameSample& sample, const RhythmGame& game);

      /// Ajoute les jugements dans events.csv (sans effet si aucune partie ouverte).
      void writeEvents(const std::vector<NoteEvent>& events);

      /// Écrit result.json puis ferme la partie. outcome : finished / failed / interrupted.
      void end(const RhythmGame& game, const std::string& outcome, double songTime);

      /// Ferme les fichiers sans écrire de bilan (destructeur).
      void close();

    private:
      std::string root_, dir_;
      std::ofstream frames_, events_;
      int sessionIndex_ = 0;
      int frameIndex_ = 0;
      int nextNote_ = 0;  ///< première note non jugée (curseur pour le lookahead)
      bool failed_ = false;
  };

}

#endif // DATASET_HPP
