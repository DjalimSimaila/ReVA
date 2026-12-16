/**
 * @file menu.hpp
 * @brief Menu de départ : écran titre (Démarrer, Options, Classements, Quitter) -> choix de
 *        la map -> choix du mode (seulement si la map en propose plusieurs).
 *
 * Logique pure (ni OpenGL ni clavier) : main traduit les touches et les boutons des manettes en
 * up/down/confirm/back et affiche lines() dans le HUD.
 */
#ifndef MENU_HPP
#define MENU_HPP

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "game/game.hpp"
#include "game/mapCatalog.hpp"

namespace reva {

  class Menu {
    public:
      enum Screen { Title, Options, Maps, Modes, ScoreMaps, Scores };
      enum Action { None, Play, Quit };

      explicit Menu(std::vector<MapEntry> maps);

      /// Un classement par chart : titre de la map, suivi du mode si elle en a plusieurs.
      struct Chart { std::string title, path; };
      const std::vector<Chart>& charts() const { return charts_; }
      /// Lignes du classement d'un chart, demandées à l'ouverture de l'écran Scores.
      using ScoreProvider = std::function<std::vector<std::string>(const std::string& chart)>;
      void setScoreProvider(ScoreProvider p) { scoreProvider_ = std::move(p); }

      void up();
      void down();
      /// Entrée : écran suivant, option modifiée, Play (mode choisi, ou map à un seul mode)
      /// ou Quit (écran titre).
      Action confirm();
      /// Retour : écran précédent (rien sur l'écran titre).
      void back();

      /// Après une partie : choix du mode de la map jouée, ou liste des maps si elle n'a
      /// qu'un mode.
      void returnToModes();

      /// Option « Contrôle » : inclinaison (Position, par défaut) ou tap + retour.
      RhythmGame::Mode gameplay() const { return gameplay_; }
      void setGameplay(RhythmGame::Mode m) { gameplay_ = m; }

      Screen screen() const { return screen_; }
      const std::vector<MapEntry>& maps() const { return maps_; }
      const MapEntry* selectedMap() const;
      const MapMode* selectedMode() const;

      /// Lignes ASCII à afficher ; au plus maxVisible éléments de liste à la fois.
      std::vector<std::string> lines(int maxVisible = 6) const;

    private:
      int count() const;  ///< éléments de l'écran courant
      int& cursor();

      std::vector<MapEntry> maps_;
      std::vector<Chart> charts_;
      ScoreProvider scoreProvider_;
      std::vector<std::string> scoreLines_;  ///< classement affiché (écran Scores)
      Screen screen_ = Title;
      RhythmGame::Mode gameplay_ = RhythmGame::Position;
      int titleCursor_ = 0, optionCursor_ = 0, mapCursor_ = 0, modeCursor_ = 0,
          scoreCursor_ = 0;
  };

}

#endif // MENU_HPP
