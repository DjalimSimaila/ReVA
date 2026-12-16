#include "game/menu.hpp"

#include <algorithm>
#include <iterator>

namespace reva {

  namespace {
    const char* const titleItems[] = {"Demarrer", "Options", "Classements", "Quitter"};

    const char* gameplayName(RhythmGame::Mode m) {
      return m == RhythmGame::Position ? "Controle : Inclinaison" : "Controle : Tap + retour";
    }
  }

  Menu::Menu(std::vector<MapEntry> maps) : maps_(std::move(maps)) {
    for (const MapEntry& map : maps_)
      for (const MapMode& mode : map.modes)
        charts_.push_back({map.modes.size() > 1 ? map.title + " - " + mode.name : map.title,
                           mode.chart});
  }

  int Menu::count() const {
    switch (screen_) {
      case Title:   return (int)std::size(titleItems);
      case Options: return 2;  // contrôle, retour
      case Maps:    return (int)maps_.size();
      case Modes:   return selectedMap() ? (int)selectedMap()->modes.size() : 0;
      case ScoreMaps: return (int)charts_.size();
      case Scores:  return 0;  // rien à choisir
    }
    return 0;
  }

  int& Menu::cursor() {
    switch (screen_) {
      case Title:   return titleCursor_;
      case Options: return optionCursor_;
      case Maps:    return mapCursor_;
      case ScoreMaps: return scoreCursor_;
      case Modes:
      case Scores:  break;
    }
    return modeCursor_;
  }

  void Menu::up() {
    const int n = count();
    if (n > 0) cursor() = (cursor() + n - 1) % n;
  }

  void Menu::down() {
    const int n = count();
    if (n > 0) cursor() = (cursor() + 1) % n;
  }

  Menu::Action Menu::confirm() {
    switch (screen_) {
      case Title:
        if (titleCursor_ == 3) return Quit;
        screen_ = titleCursor_ == 1 ? Options : titleCursor_ == 2 ? ScoreMaps : Maps;
        optionCursor_ = 0;
        return None;
      case Options:
        if (optionCursor_ == 0)
          gameplay_ = gameplay_ == RhythmGame::Position ? RhythmGame::Tap : RhythmGame::Position;
        else
          screen_ = Title;
        return None;
      case Maps:
        if (maps_.empty()) return None;
        modeCursor_ = 0;
        if (maps_[mapCursor_].modes.size() == 1) return Play;  // pas d'écran des modes
        screen_ = Modes;
        return None;
      case Modes:
        return selectedMode() ? Play : None;
      case ScoreMaps:
        if (charts_.empty()) return None;
        scoreLines_ = scoreProvider_ ? scoreProvider_(charts_[scoreCursor_].path)
                                     : std::vector<std::string>();
        screen_ = Scores;
        return None;
      case Scores:
        screen_ = ScoreMaps;
        return None;
    }
    return None;
  }

  void Menu::back() {
    if (screen_ == Modes) screen_ = Maps;
    else if (screen_ == Scores) screen_ = ScoreMaps;
    else screen_ = Title;
  }

  void Menu::returnToModes() {
    if (maps_.empty()) screen_ = Title;
    else screen_ = selectedMap() && selectedMap()->modes.size() > 1 ? Modes : Maps;
  }

  const MapEntry* Menu::selectedMap() const {
    if (mapCursor_ < 0 || mapCursor_ >= (int)maps_.size()) return nullptr;
    return &maps_[mapCursor_];
  }

  const MapMode* Menu::selectedMode() const {
    const MapEntry* m = selectedMap();
    if (!m || modeCursor_ < 0 || modeCursor_ >= (int)m->modes.size()) return nullptr;
    return &m->modes[modeCursor_];
  }

  std::vector<std::string> Menu::lines(int maxVisible) const {
    std::vector<std::string> out;
    std::vector<std::string> items;
    int cur = 0;
    switch (screen_) {
      case Title:
        out = {"R e V A", "Jeu de rythme a inclinaison", ""};
        items.assign(std::begin(titleItems), std::end(titleItems));
        cur = titleCursor_;
        break;
      case Options:
        out = {"Options", ""};
        items = {gameplayName(gameplay_), "Retour"};
        cur = optionCursor_;
        break;
      case Maps:
        out = {"Choix de la map", ""};
        if (maps_.empty()) out.push_back("Aucune map dans assets/maps");
        for (const MapEntry& m : maps_) items.push_back(m.title);
        cur = mapCursor_;
        break;
      case Modes:
        out = {selectedMap() ? selectedMap()->title : std::string(), "Choix du mode", ""};
        if (selectedMap())
          for (const MapMode& m : selectedMap()->modes) items.push_back(m.name);
        cur = modeCursor_;
        break;
      case ScoreMaps:
        out = {"Classements", ""};
        if (charts_.empty()) out.push_back("Aucune map dans assets/maps");
        for (const Chart& c : charts_) items.push_back(c.title);
        cur = scoreCursor_;
        break;
      case Scores:
        out = {"Classement", charts_[scoreCursor_].title, ""};
        out.insert(out.end(), scoreLines_.begin(), scoreLines_.end());
        out.push_back("");
        out.push_back("Retour/Gauche : precedent   Echap : quitter");
        return out;
    }

    // Fenêtre glissante autour du curseur.
    const int n = (int)items.size();
    maxVisible = std::max(1, maxVisible);
    int first = std::max(0, std::min(cur - maxVisible / 2, n - maxVisible));
    const int last = std::min(n, first + maxVisible);
    if (first > 0) out.push_back("...");
    for (int i = first; i < last; ++i)
      out.push_back(i == cur ? "> " + items[i] + " <" : items[i]);
    if (last < n) out.push_back("...");

    out.push_back("");
    if (screen_ == Maps) out.push_back(gameplayName(gameplay_));
    out.push_back(screen_ == Options ? "Haut/Bas : choisir   Entree/Droite : changer"
                                     : "Haut/Bas : choisir   Entree/Droite : valider");
    if (screen_ != Title) out.push_back("Retour/Gauche : precedent   Echap : quitter");
    return out;
  }

}
