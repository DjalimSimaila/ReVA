#include "game/leaderboard.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <utility>

#include "game/mapCatalog.hpp"

namespace fs = std::filesystem;

namespace reva {

  namespace {

    const char* const bom = "\xEF\xBB\xBF";
    const char* const header =
        "map;titre;pseudo;score;precision;combo_max;miss;controle;date";

    /// ASCII, sans séparateur ni espace final : aucun champ n'a besoin de guillemets.
    std::string field(const std::string& s) {
      std::string out = toAscii(s);
      for (char& c : out)
        if (c == ';' || c == '"' || (unsigned char)c < 0x20) c = ' ';
      while (!out.empty() && out.back() == ' ') out.pop_back();
      return out;
    }

    std::string lower(std::string s) {
      for (char& c : s) c = (char)std::tolower((unsigned char)c);
      return s;
    }

    std::string toLine(const ScoreEntry& e) {
      char acc[32];
      std::snprintf(acc, sizeof(acc), "%.2f", e.accuracy);
      std::string accuracy(acc);
      std::replace(accuracy.begin(), accuracy.end(), '.', ',');
      std::ostringstream out;
      out << e.map << ';' << e.title << ';' << e.pseudo << ';' << e.score << ';' << accuracy
          << ';' << e.maxCombo << ';' << e.misses << ';' << e.control << ';' << e.date;
      return out.str();
    }

    bool parseLine(const std::string& line, ScoreEntry& e) {
      std::vector<std::string> f;
      std::istringstream in(line);
      for (std::string s; std::getline(in, s, ';');) f.push_back(s);
      if (f.size() < 4 || f[0].empty() || f[2].empty()) return false;
      f.resize(9);
      char* end = nullptr;
      e.score = (int)std::strtol(f[3].c_str(), &end, 10);
      if (end == f[3].c_str()) return false;
      std::replace(f[4].begin(), f[4].end(), ',', '.');
      e.map = f[0];
      e.title = f[1];
      e.pseudo = toAscii(f[2]);
      e.accuracy = std::atof(f[4].c_str());
      e.maxCombo = std::atoi(f[5].c_str());
      e.misses = std::atoi(f[6].c_str());
      e.control = f[7];
      e.date = f[8];
      return true;
    }

    std::string today() {
      const std::time_t t = std::time(nullptr);
      char buf[32];
      std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", std::localtime(&t));
      return buf;
    }

  }

  Leaderboard::Leaderboard(std::string path) : path_(std::move(path)) { reload(); }

  void Leaderboard::reload() {
    flush();
    std::ifstream in(path_, std::ios::binary);
    if (!in) {
      std::error_code ec;
      if (!fs::exists(path_, ec)) saved_.clear();  // supprimé : classement remis à zéro
      return;                                      // verrouillé : on garde l'existant
    }
    saved_.clear();
    int number = 0;
    for (std::string line; std::getline(in, line);) {
      ++number;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (number == 1 || line.find_first_not_of(';') == std::string::npos) continue;
      ScoreEntry e;
      if (parseLine(line, e)) saved_.push_back(e);
      else std::cerr << "Classement : " << path_ << " ligne " << number << " ignoree"
                     << std::endl;
    }
  }

  bool Leaderboard::flush() {
    if (pending_.empty()) return true;
    // Le fichier peut avoir été édité sans fin de ligne finale.
    bool empty = true, newline = true;
    {
      std::ifstream in(path_, std::ios::binary | std::ios::ate);
      if (in && in.tellg() > 0) {
        empty = false;
        in.seekg(-1, std::ios::end);
        newline = in.get() == '\n';
      }
    }
    std::string text;
    if (empty) text = std::string(bom) + header + "\r\n";
    else if (!newline) text = "\r\n";
    for (const ScoreEntry& e : pending_) text += toLine(e) + "\r\n";

    std::ofstream out(path_, std::ios::binary | std::ios::app);
    if (!out || !out.write(text.data(), (std::streamsize)text.size()).flush()) {
      std::cerr << "Classement : impossible d'ecrire " << path_
                << " (ouvert dans Excel ?)" << std::endl;
      return false;
    }
    saved_.insert(saved_.end(), pending_.begin(), pending_.end());
    pending_.clear();
    return true;
  }

  bool Leaderboard::add(ScoreEntry e) {
    e.map = field(e.map);
    e.title = field(e.title);
    e.pseudo = field(e.pseudo);
    if (e.pseudo.empty()) e.pseudo = anonymous;
    e.control = field(e.control);
    if (e.date.empty()) e.date = today();
    pending_.push_back(std::move(e));
    reload();  // écrit, puis reprend aussi les parties des autres instances
    return pending_.empty();
  }

  std::vector<ScoreEntry> Leaderboard::ranking(const std::string& mapName) const {
    const std::string map = field(mapName);
    std::vector<ScoreEntry> all;
    for (const std::vector<ScoreEntry>* list : {&saved_, &pending_})
      for (const ScoreEntry& e : *list)
        if (e.map == map) all.push_back(e);
    // Stable : à égalité, le premier à avoir fait le score reste devant.
    std::stable_sort(all.begin(), all.end(), [](const ScoreEntry& a, const ScoreEntry& b) {
      return a.score > b.score;
    });
    std::vector<ScoreEntry> best;
    std::set<std::string> seen;
    for (const ScoreEntry& e : all)
      if (e.pseudo == anonymous || seen.insert(lower(e.pseudo)).second) best.push_back(e);
    return best;
  }

  std::vector<std::string> Leaderboard::lines(const std::string& map, int maxRows,
                                              const std::string& highlight) const {
    const std::vector<ScoreEntry> list = ranking(map);
    if (list.empty()) return {"Aucun score pour l'instant"};
    const std::string me = lower(field(highlight));
    std::vector<std::string> out;
    for (int i = 0; i < (int)list.size(); ++i) {
      const ScoreEntry& e = list[i];
      const bool mine = !me.empty() && e.pseudo != anonymous && lower(e.pseudo) == me;
      if (i >= maxRows && !mine) continue;
      char row[128];
      std::snprintf(row, sizeof(row), "%d. %.20s   %d   %.1f %%", i + 1, e.pseudo.c_str(),
                    e.score, e.accuracy);
      if (i > maxRows) out.push_back("...");
      out.push_back(mine ? "> " + std::string(row) + " <" : std::string(row));
    }
    return out;
  }

  std::string Leaderboard::mapId(const std::string& chart, const std::string& mapsDir) {
    std::error_code ec;
    const fs::path full = fs::weakly_canonical(chart, ec);
    if (ec) return chart;
    const fs::path root = fs::weakly_canonical(mapsDir, ec);
    const fs::path rel = ec ? fs::path() : full.lexically_relative(root);
    const bool inside = !rel.empty() && *rel.begin() != "..";
    return (inside ? rel : full).generic_u8string();
  }

  void Leaderboard::type(std::string& pseudo, const std::string& typed) {
    for (const char c : toAscii(typed)) {
      if (c == '\b') {
        if (!pseudo.empty()) pseudo.pop_back();
        continue;
      }
      const bool alnum = std::isalnum((unsigned char)c) != 0;
      const bool mark = c == ' ' || c == '_' || c == '-' || c == '.';
      // Pas de signe en tête : Excel lirait « -abc » comme une formule.
      if ((alnum || (mark && !pseudo.empty())) && (int)pseudo.size() < maxPseudo) pseudo += c;
    }
  }

}
