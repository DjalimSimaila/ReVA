#include "game/game.hpp"

#include <algorithm>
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

  RhythmGame::RhythmGame(std::vector<Note> notes, double approachSec, Mode mode)
      : notes_(std::move(notes)), approach_(approachSec), mode_(mode) {
    reset();
  }

  void RhythmGame::reset() {
    for (auto& n : notes_) {
      n.judged = n.holding = false;
      n.releasedAt = -1.0;
    }
    for (bool& h : held_) h = false;
    score_ = 0;
    combo_ = 0;
    maxCombo_ = 0;
    hp_ = 100;
    for (int& c : counts_) c = 0;
    judgedCount_ = 0;
    errorSum_ = 0.0;
    errorCount_ = 0;
    hasJudgement_ = false;
    lastJudgement_ = Miss;
    lastJudgementTime_ = -1.0;
    lastJudgementDir_ = -1;
    events_.clear();
  }

  void RhythmGame::update(double nowSec) {
    if (failed()) return;
    for (auto& n : notes_) {
      if (n.judged) continue;
      const int index = static_cast<int>(&n - notes_.data());

      if (n.holding) {
        const bool ended = nowSec >= n.endTime;
        if (n.releasedAt < 0.0) {
          if (!ended) continue;
          n.judged = true;                        // tenue jusqu'au bout
          applyJudgement(Perfect, nowSec, n.dir, true, index, 0.0, true);
        } else if (ended || nowSec - n.releasedAt > holdGrace) {
          // Relâchée : près de la fin c'est jugé, trop tôt c'est raté.
          const double early = (n.endTime - n.releasedAt) / tailLeniency;
          n.judged = true;
          applyJudgement(early > badWindow ? Miss : judgeFor(std::max(0.0, early)),
                         nowSec, n.dir, true, index, n.releasedAt - n.endTime, true);
        }
        if (n.judged) n.holding = false;
        continue;
      }

      // Position : déjà penché du bon côté quand la note arrive -> Perfect.
      if (mode_ == Position && held_[n.dir] && nowSec >= n.hitTime) {
        hit(n, index, 0.0, nowSec);
        continue;
      }

      if (nowSec - n.hitTime > badWindow) {
        n.judged = true;
        applyJudgement(Miss, nowSec, n.dir, true, index, nowSec - n.hitTime, false);
        // Hold jamais attrapé : la queue est ratée aussi, mais un seul malus de PV.
        if (n.isHold()) applyJudgement(Miss, nowSec, n.dir, false, index, 0.0, true);
      }
    }
  }

  void RhythmGame::tap(int dir, double nowSec) {
    if (dir < 0 || dir > 3 || failed()) return;
    held_[dir] = true;

    // Reprise d'un hold relâché par erreur : ne consomme pas une autre note.
    for (auto& n : notes_)
      if (n.holding && n.dir == dir) {
        n.releasedAt = -1.0;
        return;
      }

    if (mode_ == Position) {
      // Arrivé dans la direction après la note (sinon update() la donne en Perfect) :
      // jugé sur le retard, la plus ancienne note en attente d'abord.
      for (auto& n : notes_)
        if (!n.judged && !n.holding && n.dir == dir && n.hitTime <= nowSec &&
            nowSec - n.hitTime <= badWindow) {
          const double err = nowSec - n.hitTime;
          errorSum_ += err;
          errorCount_++;
          hit(n, static_cast<int>(&n - notes_.data()), err, nowSec);
          return;
        }
      return;
    }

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
    const double err = nowSec - n.hitTime;
    errorSum_ += err;
    errorCount_++;
    hit(n, best, err, nowSec);
  }

  void RhythmGame::hit(Note& n, int index, double dt, double nowSec) {
    if (n.isHold()) n.holding = true;
    else n.judged = true;
    applyJudgement(judgeFor(dt), nowSec, n.dir, true, index, dt, false);
  }

  void RhythmGame::release(int dir, double nowSec) {
    if (dir < 0 || dir > 3) return;
    held_[dir] = false;
    for (auto& n : notes_)
      if (n.holding && n.dir == dir && n.releasedAt < 0.0) n.releasedAt = nowSec;
  }

  void RhythmGame::syncHeld(const bool held[4], double nowSec) {
    for (int d = 0; d < 4; ++d) held_[d] = held[d];
    for (auto& n : notes_) {
      if (!n.holding) continue;
      if (held[n.dir]) n.releasedAt = -1.0;
      else if (n.releasedAt < 0.0) n.releasedAt = nowSec;
    }
  }

  bool RhythmGame::finished() const {
    for (const Note& n : notes_)
      if (!n.judged) return false;
    return true;
  }

  void RhythmGame::applyJudgement(Judgement j, double nowSec, int dir, bool affectHp,
                                  int noteIndex, double errorSec, bool tail) {
    counts_[j]++;
    judgedCount_++;
    score_ += baseScore(j);
    if (affectHp) hp_ += hpDelta(j);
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
    lastJudgementDir_ = dir;
    hasJudgement_ = true;
    events_.push_back({nowSec, noteIndex, dir, j, errorSec, tail});
  }

  std::vector<NoteEvent> RhythmGame::takeNoteEvents() {
    std::vector<NoteEvent> out;
    out.swap(events_);
    return out;
  }

  double RhythmGame::endTime() const {
    double end = 0.0;
    for (const Note& n : notes_) end = std::max(end, std::max(n.hitTime, n.endTime));
    return end;
  }

  double RhythmGame::meanErrorMs() const {
    return errorCount_ ? 1000.0 * errorSum_ / errorCount_ : 0.0;
  }

  double RhythmGame::accuracy() const {
    if (judgedCount_ == 0) return 100.0;
    double sum = 300.0 * counts_[Perfect] + 200.0 * counts_[Great] +
                 100.0 * counts_[Good] + 50.0 * counts_[Bad];
    return 100.0 * sum / (300.0 * judgedCount_);
  }

}
