#include "game/mapCatalog.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>

#include <nlohmann/json.hpp>

namespace fs = std::filesystem;

namespace reva {

  namespace {

    bool readJson(const fs::path& p, nlohmann::json& out) {
      std::ifstream in(p);
      if (!in) return false;
      try {
        in >> out;
      } catch (const std::exception&) {
        return false;
      }
      return out.is_object();
    }

    std::string norm(const fs::path& p) { return p.lexically_normal().generic_string(); }

    /// Titre d'une map sans info.json : champ "title" du chart, sinon le nom donné.
    std::string chartTitle(const fs::path& chart, const std::string& fallback) {
      nlohmann::json j;
      if (readJson(chart, j) && j.contains("title") && j["title"].is_string())
        return j["title"].get<std::string>();
      return fallback;
    }

    std::string lower(std::string s) {
      for (char& c : s) c = (char)std::tolower((unsigned char)c);
      return s;
    }

  }

  std::string toAscii(const std::string& s) {
    // U+00C0..U+00FF (UTF-8 : 0xC3 0x80..0xBF) sans accent.
    static const char latin1[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
      const unsigned char c = (unsigned char)s[i];
      if (c < 0x80) { out += (char)c; continue; }
      if (c == 0xC3 && i + 1 < s.size()) {
        const unsigned char d = (unsigned char)s[i + 1];
        if (d >= 0x80 && d <= 0xBF) { out += latin1[d - 0x80]; ++i; continue; }
      }
      // Autre caractère multi-octet : un seul '?', octets de continuation sautés.
      out += '?';
      while (i + 1 < s.size() && ((unsigned char)s[i + 1] & 0xC0) == 0x80) ++i;
    }
    return out;
  }

  std::vector<MapMode> defaultModes(const std::string& chart) {
    MapMode normal;
    normal.name = "Normal";
    normal.chart = chart;
    return {normal};
  }

  std::vector<MapEntry> scanMaps(const std::string& rootStr) {
    std::vector<MapEntry> maps;
    const fs::path root(rootStr);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
      std::cerr << "Maps : dossier introuvable " << rootStr << std::endl;
      return maps;
    }
    std::vector<fs::path> entries;
    for (const fs::directory_entry& e : fs::directory_iterator(root, ec)) entries.push_back(e.path());
    std::sort(entries.begin(), entries.end());

    // 1) Dossiers décrits par info.json : modes explicites.
    std::set<std::string> referenced;
    for (const fs::path& dir : entries) {
      const fs::path info = dir / "info.json";
      if (!fs::is_directory(dir, ec) || !fs::exists(info, ec)) continue;
      nlohmann::json j;
      if (!readJson(info, j)) {
        std::cerr << "Maps : " << norm(info) << " illisible, ignore" << std::endl;
        continue;
      }
      if (j.value("hidden", false)) continue;  // masqué du menu
      MapEntry entry;
      entry.folder = norm(dir);
      entry.title = toAscii(j.value("title", dir.filename().string()));
      if (j.contains("modes") && j["modes"].is_array()) {
        for (const nlohmann::json& m : j["modes"]) {
          if (!m.is_object()) continue;
          MapMode mode;
          mode.chart = norm(dir / m.value("chart", std::string("map.json")));
          referenced.insert(mode.chart);
          if (!fs::exists(mode.chart, ec)) {
            std::cerr << "Maps : chart absent " << mode.chart << std::endl;
            continue;
          }
          mode.name = toAscii(m.value("name", std::string("Normal")));
          mode.approach = m.value("approach_s", 0.0);
          entry.modes.push_back(mode);
        }
      } else if (fs::exists(dir / "map.json", ec)) {
        entry.modes = defaultModes(norm(dir / "map.json"));
        referenced.insert(norm(dir / "map.json"));
      }
      if (entry.modes.empty()) {
        std::cerr << "Maps : aucun mode jouable dans " << norm(info) << std::endl;
        continue;
      }
      maps.push_back(entry);
    }

    // 2) Dossiers avec seulement map.json, et .json à la racine : modes par défaut.
    for (const fs::path& p : entries) {
      fs::path chart;
      std::string name;
      if (fs::is_directory(p, ec)) {
        if (fs::exists(p / "info.json", ec) || !fs::exists(p / "map.json", ec)) continue;
        chart = p / "map.json";
        name = p.filename().string();
      } else if (p.extension() == ".json") {
        chart = p;
        name = p.stem().string();
      } else {
        continue;
      }
      if (referenced.count(norm(chart))) continue;  // déjà un mode d'une autre map
      MapEntry entry;
      entry.folder = norm(p);
      entry.title = toAscii(chartTitle(chart, name));
      entry.modes = defaultModes(norm(chart));
      maps.push_back(entry);
    }

    std::stable_sort(maps.begin(), maps.end(), [](const MapEntry& a, const MapEntry& b) {
      return lower(a.title) < lower(b.title);
    });
    return maps;
  }

}
