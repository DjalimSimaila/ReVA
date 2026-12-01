#include "game/game.hpp"

#include <cmath>
#include <utility>

namespace reva {

  namespace {

    // Score de base par jugement (inspiré d'osu!mania).
    int baseScore(Judgement j) {
      switch (j) {
        case Perfect: return 300;
        case Great:   return 200;
        case Good:    return 100;
        case Bad:     return 50;
        case Miss:    return 0;
      }
      return 0;
    }

    // Gain/perte de PV : bien jouer soigne, rater fait très mal.
    int hpDelta(Judgement j) {
      switch (j) {
        case Perfect:
        case Great: return 2;
        case Good:
        case Bad:   return 1;
        case Miss:  return -8;
      }
      return 0;
    }

    Judgement judgeFor(double dt) {
      double a = std::fabs(dt);
      if (a <= RhythmGame::perfectWindow) return Perfect;
      if (a <= RhythmGame::greatWindow)   return Great;
      if (a <= RhythmGame::goodWindow)    return Good;
      return Bad;  // tap() ne retient que les notes à moins de badWindow
    }

  }

  RhythmGame::RhythmGame(std::vector<Note> notes, double approachSec)
      : notes_(std::move(notes)), approach_(approachSec) {
    reset();
  }

  void RhythmGame::reset() {
    for (auto& n : notes_) n.judged = false;
    score_ = 0;
    combo_ = 0;
    maxCombo_ = 0;
    hp_ = 100;
    for (int& c : counts_) c = 0;
    judgedCount_ = 0;
    hasJudgement_ = false;
    lastJudgement_ = Miss;
    lastJudgementTime_ = -1.0;
  }

  void RhythmGame::update(double nowSec) {
    for (auto& n : notes_) {
      if (!n.judged && nowSec - n.hitTime > badWindow) {
        n.judged = true;
        applyJudgement(Miss, nowSec);
      }
    }
  }

  void RhythmGame::tap(int dir, double nowSec) {
    if (dir < 0 || dir > 3) return;

    // Note non jugée la plus proche de cette direction, dans la fenêtre Bad.
    int best = -1;
    double bestDt = badWindow + 1.0;
    for (int i = 0; i < (int)notes_.size(); ++i) {
      const Note& n = notes_[i];
      if (n.judged || n.dir != dir) continue;
      double dt = std::fabs(nowSec - n.hitTime);
      if (dt <= badWindow && dt < bestDt) {
        bestDt = dt;
        best = i;
      }
    }
    if (best < 0) return;

    Note& n = notes_[best];
    n.judged = true;
    applyJudgement(judgeFor(nowSec - n.hitTime), nowSec);
  }

  void RhythmGame::applyJudgement(Judgement j, double nowSec) {
    counts_[j]++;
    judgedCount_++;
    score_ += baseScore(j);
    hp_ += hpDelta(j);
    if (hp_ < 0) hp_ = 0;
    if (hp_ > 100) hp_ = 100;

    if (j == Miss) {
      combo_ = 0;
    } else {
      combo_++;
      if (combo_ > maxCombo_) maxCombo_ = combo_;
    }

    lastJudgement_ = j;
    lastJudgementTime_ = nowSec;
    hasJudgement_ = true;
  }

  double RhythmGame::accuracy() const {
    if (judgedCount_ == 0) return 100.0;
    double sum = 300.0 * counts_[Perfect] + 200.0 * counts_[Great] +
                 100.0 * counts_[Good] + 50.0 * counts_[Bad];
    return 100.0 * sum / (300.0 * judgedCount_);
  }

}
