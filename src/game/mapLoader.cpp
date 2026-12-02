#include "game/mapLoader.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <random>

namespace reva {

  namespace {
    // Générateur pseudo-aléatoire déterministe pour genMap.
    int randomDir(std::mt19937& rng) {
      std::uniform_int_distribution<int> dist(0, 3);
      return dist(rng);
    }
  }

  bool loadMap(const std::string& path, Beatmap& out) {
    std::ifstream file(path);
    if (!file) return false;

    nlohmann::json j;
    try {
      file >> j;
    } catch (const std::exception&) {
      return false;
    }

    out.approach = j.value("approach_s", 1.5);
    out.bpm = j.value("bpm", 120.0);
    out.audioOffset = j.value("audio_offset_ms", 0.0) / 1000.0;
    out.audio = j.value("audio", std::string());
    if (!out.audio.empty() && out.audio[0] != '/') {
      const size_t slash = path.find_last_of('/');
      if (slash != std::string::npos) out.audio = path.substr(0, slash + 1) + out.audio;
    }
    out.notes.clear();
    if (!j.contains("notes") || !j["notes"].is_array()) return false;

    for (const auto& item : j["notes"]) {
      Note note;
      note.hitTime = item.value("t", 0.0) / 1000.0;  // ms -> s
      note.dir = item.value("dir", 0);
    note.endTime = item.value("end", 0.0) / 1000.0;  // hold si end > t
      note.judged = false;
      if (note.dir < 0 || note.dir > 3) continue;
      out.notes.push_back(note);
    }

    std::sort(out.notes.begin(), out.notes.end(),
        [](const Note& a, const Note& b) { return a.hitTime < b.hitTime; });

    // Une seule feuille : rien ne peut se jouer pendant un hold.
    for (size_t i = 1; i < out.notes.size(); ++i)
      if (out.notes[i - 1].isHold() && out.notes[i].hitTime < out.notes[i - 1].endTime)
        std::cerr << path << " : note a " << out.notes[i].hitTime
                  << " s pendant un hold, injouable." << std::endl;
    return true;
  }

  bool saveMap(const std::string& path, const Beatmap& map) {
    nlohmann::json j;
    j["approach_s"] = map.approach;
    j["bpm"] = map.bpm;
    if (!map.audio.empty()) {
      j["audio"] = map.audio;
      j["audio_offset_ms"] = map.audioOffset * 1000.0;
    }
    j["notes"] = nlohmann::json::array();
    for (const Note& n : map.notes) {
      nlohmann::json item = {
          {"t", (int)std::lround(n.hitTime * 1000.0)},
          {"dir", n.dir},
      };
      if (n.isHold()) item["end"] = (int)std::lround(n.endTime * 1000.0);
      j["notes"].push_back(item);
    }

    std::ofstream file(path);
    if (!file) return false;
    file << j.dump(2) << std::endl;
    return true;
  }

  std::vector<Note> genMap(int bpm, int bars, double offsetMs, unsigned seed,
                           int beatsPerNote) {
    std::vector<Note> notes;
    if (bpm <= 0 || bars <= 0 || beatsPerNote <= 0) return notes;

    std::mt19937 rng(seed);
    const double beatMs = 60000.0 / bpm;
    int prevDir = -1;
    int run = 0;

    for (int i = 0; i < bars * 4; i += beatsPerNote) {
      int dir = randomDir(rng);
      if (dir == prevDir && run >= 2) {
        // Deux fois la même direction suffit : on en choisit une autre.
        dir = (dir + 1 + (int)(rng() % 3)) % 4;
      }
      run = (dir == prevDir) ? run + 1 : 1;
      prevDir = dir;

      Note note;
      note.hitTime = (offsetMs + i * beatMs) / 1000.0;
      note.dir = dir;
      note.judged = false;
      notes.push_back(note);
    }
    return notes;
  }

}
