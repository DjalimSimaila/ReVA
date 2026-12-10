/**
 * @file mapCatalog.hpp
 * @brief Catalogue des maps jouables (dossier assets/maps) et de leurs modes, pour le menu.
 *
 * Une map est trouvée de trois façons dans le dossier racine :
 *  - un sous-dossier avec `info.json` : titre et liste de modes explicites ;
 *  - un sous-dossier avec seulement `map.json` : un seul mode, « Normal » ;
 *  - un fichier `.json` posé directement à la racine : un seul mode, « Normal ».
 *
 * La règle de jeu (inclinaison ou tap) ne dépend pas de la map : c'est une option du menu.
 *
 * Format de `info.json` (chemins des charts relatifs au dossier de la map) :
 * @code
 * {
 *   "title": "Ma musique",
 *   "modes": [
 *     {"name": "Normal", "chart": "map.json"},
 *     {"name": "Facile", "chart": "easy.json", "approach_s": 3.0}
 *   ]
 * }
 * @endcode
 * Un chart cité par un `info.json` n'est pas listé une seconde fois comme map à part.
 * `{"hidden": true}` masque le dossier (chart gardé pour les outils, absent du menu).
 */
#ifndef MAP_CATALOG_HPP
#define MAP_CATALOG_HPP

#include <string>
#include <vector>

namespace reva {

  /// Une façon de jouer une map : un chart (fichier de notes) et ses réglages.
  struct MapMode {
    std::string name;    ///< affiché dans le menu (ASCII)
    std::string chart;   ///< chemin du JSON de notes (voir loadMap)
    double approach = 0.0;  ///< approche des notes imposée (s), 0 : réglage courant
  };

  /// Une map du menu : un titre et au moins un mode.
  struct MapEntry {
    std::string title;
    std::string folder;  ///< dossier (ou fichier) d'origine, pour les messages
    std::vector<MapMode> modes;
  };

  /// Mode proposé quand la map ne les précise pas : « Normal » sur ce chart.
  std::vector<MapMode> defaultModes(const std::string& chart);

  /// Parcourt root (non récursif au-delà d'un niveau de sous-dossier) ; maps triées par
  /// titre. Les entrées illisibles sont signalées sur std::cerr et ignorées.
  std::vector<MapEntry> scanMaps(const std::string& root);

  /// Remplace les caractères non ASCII (le HUD n'affiche que l'ASCII) : lettres
  /// accentuées courantes -> lettre sans accent, le reste -> '?'.
  std::string toAscii(const std::string& utf8);

}

#endif // MAP_CATALOG_HPP
