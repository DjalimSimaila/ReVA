/**
 * @file leaderboard.hpp
 * @brief Classements par map, gardés d'une session à l'autre dans un CSV lisible par Excel.
 *
 * Une ligne par partie enregistrée, toutes maps confondues (colonne « map » = chemin du
 * chart relatif à assets/maps). Le fichier est toujours complété, jamais réécrit : séparateur
 * « ; », virgule décimale et BOM UTF-8, pour qu'un Excel français l'ouvre directement.
 */
#ifndef LEADERBOARD_HPP
#define LEADERBOARD_HPP

#include <string>
#include <vector>

namespace reva {

  /// Une partie terminée.
  struct ScoreEntry {
    std::string map;      ///< identifiant de la map (Leaderboard::mapId)
    std::string title;    ///< titre affiché, pour relire le fichier
    std::string pseudo;
    int score = 0;
    double accuracy = 0.0;
    int maxCombo = 0;
    int misses = 0;
    std::string control;  ///< « Inclinaison » ou « Tap »
    std::string date;     ///< vide : date du jour, remplie par add()
  };

  class Leaderboard {
    public:
      static constexpr const char* anonymous = "Anonyme";
      static constexpr int maxPseudo = 12;

      explicit Leaderboard(std::string path);
      ~Leaderboard() { flush(); }
      Leaderboard(const Leaderboard&) = delete;
      Leaderboard& operator=(const Leaderboard&) = delete;

      /// Ajoute une partie. Faux si le fichier n'est pas inscriptible (ouvert dans Excel) :
      /// la partie reste en mémoire et l'écriture est retentée au prochain appel.
      bool add(ScoreEntry entry);

      /// Relit le fichier (modifié à la main, ou par l'autre instance d'un duel).
      void reload();

      /// Classement d'une map, du meilleur au moins bon : la meilleure partie de chaque
      /// pseudo (sans tenir compte de la casse) et toutes les parties anonymes.
      std::vector<ScoreEntry> ranking(const std::string& map) const;

      /// Lignes ASCII du classement : les maxRows premiers, et la ligne du pseudo highlight
      /// (marquée « > < ») même s'il est plus loin.
      std::vector<std::string> lines(const std::string& map, int maxRows,
                                     const std::string& highlight = "") const;

      /// Identifiant stable d'un chart : chemin relatif à mapsDir si possible.
      static std::string mapId(const std::string& chart, const std::string& mapsDir);

      /// Applique une saisie à un pseudo : lettres, chiffres, espace, « _ », « - » et « . »
      /// (accents retirés) ; '\b' efface. Le premier caractère est une lettre ou un chiffre.
      static void type(std::string& pseudo, const std::string& typed);

    private:
      bool flush();

      std::string path_;
      std::vector<ScoreEntry> saved_;    ///< contenu du fichier
      std::vector<ScoreEntry> pending_;  ///< pas encore écrites
  };

}

#endif // LEADERBOARD_HPP
