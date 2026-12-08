/**
 * @file mapLoader.hpp
 * @brief Chargement / sauvegarde des maps JSON et générateur de maps.
 */
#ifndef MAP_LOADER_HPP
#define MAP_LOADER_HPP

#include <string>
#include <vector>

#include "game/game.hpp"

namespace reva {

  /// Map chargée depuis un JSON : {"approach_s": 1.5, "notes": [{"t": 500, "dir": 2}, ...]}
  /// Note longue : ajouter "end" (ms), ex. {"t": 500, "end": 1500, "dir": 2}.
  /// "t" est en millisecondes depuis le début de la map, "dir" suit l'ordre 0=up..3=right.
  struct Beatmap {
    double approach = 1.5;
    double bpm = 120.0;       ///< métronome, si pas de musique
    double audioOffset = 0.0; ///< secondes sautées au début du fichier (silence mp3...)
    std::string audio;        ///< fichier audio (chemin relatif à la map), optionnel
    std::vector<Note> notes;
  };

  bool loadMap(const std::string& path, Beatmap& out);
  bool saveMap(const std::string& path, const Beatmap& map);

  /// Map régulière : une note par temps, direction pseudo-aléatoire sans 3 fois la même
  /// direction de suite. beatsPerNote espace les notes (2 conseillé à l'inclinaison).
  /// offsetMs décale la première note (laisse le temps de démarrer).
  std::vector<Note> genMap(int bpm, int bars, double offsetMs = 1500.0, unsigned seed = 1234,
                           int beatsPerNote = 1);

}

#endif // MAP_LOADER_HPP
