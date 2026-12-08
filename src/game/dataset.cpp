#include "game/dataset.hpp"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <nlohmann/json.hpp>
#include <sstream>

#include "game/mapLoader.hpp"

namespace reva {

  namespace {

    namespace fs = std::filesystem;

    std::string localStamp(const char* format) {
      const auto now = std::chrono::system_clock::now();
      const std::time_t t = std::chrono::system_clock::to_time_t(now);
      std::tm tm{};
#ifdef _WIN32
      localtime_s(&tm, &t);
#else
      localtime_r(&t, &tm);
#endif
      char buf[64];
      std::strftime(buf, sizeof(buf), format, &tm);
      return buf;
    }

    std::string framesHeader() {
      std::ostringstream out;
      out << "frame,t,song_t,phase,frame_id,capture_t,found,calibrated,"
             "tilt_right,tilt_up,tilt_mag,tilt_angle,active_dir,"
             "score,combo,max_combo,hp,accuracy,judged,"
             "perfect,great,good,bad,miss,last_judge,last_dir";
      for (int i = 0; i < DatasetRecorder::LOOKAHEAD; ++i)
        out << ",n" << i << "_dt,n" << i << "_dir,n" << i << "_hold";
      return out.str();
    }

  }

  DatasetRecorder::~DatasetRecorder() {
    close();
  }

  bool DatasetRecorder::begin(const Beatmap& map, const std::string& mapPath,
                              const RhythmGame& game, int latencyMs) {
    if (!enabled()) return false;
    if (recording()) close();

    std::error_code ec;
    fs::create_directories(root_, ec);
    if (ec) {
      std::cerr << "Donnees : impossible de creer " << root_ << " (" << ec.message() << ")" << std::endl;
      failed_ = true;
      return false;
    }

    const std::string stamp = localStamp("%Y%m%d-%H%M%S");
    do {
      std::ostringstream name;
      name << "session_" << stamp << '_' << std::setw(3) << std::setfill('0') << sessionIndex_++;
      dir_ = (fs::path(root_) / name.str()).string();
    } while (fs::exists(dir_) && sessionIndex_ < 100000);

    fs::create_directories(dir_, ec);
    if (ec) {
      std::cerr << "Donnees : impossible de creer " << dir_ << " (" << ec.message() << ")" << std::endl;
      failed_ = true;
      return false;
    }

    nlohmann::json meta;
    meta["version"] = 1;
    meta["started_at"] = localStamp("%Y-%m-%dT%H:%M:%S");
    meta["map_path"] = mapPath;
    meta["approach_s"] = map.approach;
    meta["bpm"] = map.bpm;
    meta["audio"] = map.audio;
    meta["audio_offset_ms"] = map.audioOffset * 1000.0;
    meta["game_mode"] = game.mode() == RhythmGame::Position ? "position" : "tap";
    meta["latency_ms"] = latencyMs;
    meta["lookahead"] = LOOKAHEAD;
    meta["notes"] = nlohmann::json::array();
    for (const Note& n : map.notes) {
      nlohmann::json item = {{"t", n.hitTime}, {"dir", n.dir}};
      if (n.isHold()) item["end"] = n.endTime;
      meta["notes"].push_back(item);
    }
    {
      std::ofstream out((fs::path(dir_) / "meta.json").string(), std::ios::trunc);
      if (!out) { failed_ = true; return false; }
      out << meta.dump(2) << '\n';
    }

    frames_.open((fs::path(dir_) / "frames.csv").string(), std::ios::out | std::ios::trunc);
    events_.open((fs::path(dir_) / "events.csv").string(), std::ios::out | std::ios::trunc);
    if (!frames_ || !events_) {
      std::cerr << "Donnees : impossible d'ecrire dans " << dir_ << std::endl;
      close();
      failed_ = true;
      return false;
    }

    frames_ << std::fixed << std::setprecision(6);
    events_ << std::fixed << std::setprecision(6);
    frames_ << framesHeader() << '\n';
    events_ << "song_t,note,dir,judgement,error_ms,tail\n";
    frameIndex_ = 0;
    nextNote_ = 0;
    std::cout << "Donnees : partie enregistree dans " << dir_ << std::endl;
    return true;
  }

  void DatasetRecorder::writeFrame(const FrameSample& s, const RhythmGame& game) {
    if (!recording()) return;

    frames_ << frameIndex_++ << ',' << s.now << ',' << s.songTime << ',' << s.phase << ','
            << s.frameId << ',' << s.captureTime << ',' << (s.found ? 1 : 0) << ','
            << (s.calibrated ? 1 : 0) << ',' << s.tiltRight << ',' << s.tiltUp << ','
            << s.tiltMagnitude << ',' << s.tiltAngle << ',' << s.activeDir << ','
            << game.score() << ',' << game.combo() << ',' << game.maxCombo() << ','
            << game.hp() << ',' << game.accuracy() << ',' << game.judgedCount() << ','
            << game.count(Perfect) << ',' << game.count(Great) << ',' << game.count(Good) << ','
            << game.count(Bad) << ',' << game.count(Miss) << ','
            << (game.hasJudgement() ? static_cast<int>(game.lastJudgement()) : -1) << ','
            << game.lastJudgementDir();

    // Prochaines notes encore à juger : dt relatif au temps musical, direction, durée
    // du hold (0 pour une note simple). Les lignes manquantes sont remplies par -1.
    // Les notes ne passent que de non-jugée à jugée : un curseur évite de reparcourir
    // toute la map à chaque image.
    const std::vector<Note>& notes = game.notes();
    while (nextNote_ < static_cast<int>(notes.size()) && notes[nextNote_].judged) ++nextNote_;
    int emitted = 0;
    for (int i = nextNote_; i < static_cast<int>(notes.size()) && emitted < LOOKAHEAD; ++i) {
      const Note& n = notes[i];
      if (n.judged) continue;
      const double hold = n.isHold() ? n.endTime - n.hitTime : 0.0;
      frames_ << ',' << (n.hitTime - s.songTime) << ',' << n.dir << ',' << hold;
      ++emitted;
    }
    for (; emitted < LOOKAHEAD; ++emitted) frames_ << ",-1,-1,0";
    frames_ << '\n';
  }

  void DatasetRecorder::writeEvents(const std::vector<NoteEvent>& events) {
    if (!recording()) return;
    for (const NoteEvent& e : events)
      events_ << e.time << ',' << e.note << ',' << e.dir << ','
              << static_cast<int>(e.judgement) << ',' << e.error * 1000.0 << ','
              << (e.tail ? 1 : 0) << '\n';
  }

  void DatasetRecorder::end(const RhythmGame& game, const std::string& outcome,
                            double songTime) {
    if (!recording()) return;

    nlohmann::json result;
    result["outcome"] = outcome;
    result["song_time"] = songTime;
    result["score"] = game.score();
    result["accuracy"] = game.accuracy();
    result["combo"] = game.combo();
    result["max_combo"] = game.maxCombo();
    result["hp"] = game.hp();
    result["judged"] = game.judgedCount();
    result["mean_error_ms"] = game.meanErrorMs();
    result["perfect"] = game.count(Perfect);
    result["great"] = game.count(Great);
    result["good"] = game.count(Good);
    result["bad"] = game.count(Bad);
    result["miss"] = game.count(Miss);
    result["frames"] = frameIndex_;

    close();
    std::ofstream out((fs::path(dir_) / "result.json").string(), std::ios::trunc);
    if (out) out << result.dump(2) << '\n';
  }

  void DatasetRecorder::close() {
    if (frames_.is_open()) frames_.close();
    if (events_.is_open()) events_.close();
  }

}
