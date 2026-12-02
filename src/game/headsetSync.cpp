#include "game/headsetSync.hpp"

#include <cstdio>

namespace reva {

  int noteState(const Note& n) {
    if (n.judged) return 2;
    if (n.holding) return n.releasedAt >= 0.0 ? 3 : 1;
    return 0;
  }

  std::vector<std::string> HeadsetSync::update(const RhythmGame& game, const HeadsetFrame& f,
                                               double now, bool resync) {
    std::vector<std::string> out;
    const auto& notes = game.notes();
    char buf[256];

    if (resync || sent_.size() != notes.size()) {
      std::string m = "M " + std::to_string(notes.size());
      for (const Note& n : notes) {
        std::snprintf(buf, sizeof(buf), " %.4f %d %.4f", n.hitTime, n.dir,
                      n.isHold() ? n.endTime : 0.0);
        m += buf;
      }
      out.push_back(m);
      sent_.assign(notes.size(), 0);  // le casque repart de "tout à venir"
      judged_ = game.judgedCount();
      lastState_ = -1e9;
    }

    for (size_t i = 0; i < notes.size(); ++i) {
      const int s = noteState(notes[i]);
      if (s == sent_[i]) continue;
      sent_[i] = s;
      out.push_back("N " + std::to_string(i) + " " + std::to_string(s));
    }

    if (game.judgedCount() != judged_) {
      // Recommencer remet le compte à zéro : pas de jugement à afficher.
      if (game.judgedCount() > judged_ && game.hasJudgement())
        out.push_back("J " + std::to_string((int)game.lastJudgement()) + " " +
                      std::to_string(game.lastJudgementDir()));
      judged_ = game.judgedCount();
    }

    if (now - lastState_ >= statePeriod) {
      lastState_ = now;
      std::snprintf(buf, sizeof(buf),
                    "G %.4f %d %d %.3f %.3f %d %.1f %d %.1f %.1f %d %d %d %.2f",
                    f.songTime, f.running ? 1 : 0, f.phase, f.countdown, f.approach,
                    f.wideView ? 1 : 0, f.tiltDeg, f.activeDir, f.sheetW, f.sheetH,
                    game.score(), game.combo(), game.hp(), game.accuracy());
      out.push_back(buf);
    }
    return out;
  }

}
