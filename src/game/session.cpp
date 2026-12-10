#include "game/session.hpp"

#include <algorithm>

namespace reva {

  void GameClock::start(double now, double lead) {
    origin_ = now + lead;
    floor_ = -lead;
    paused_ = false;
  }

  void GameClock::pauseAt(double t) {
    if (paused_) return;
    floor_ = song(t);
    paused_ = true;
  }

  void GameClock::resume(double now, double countdown) {
    if (!paused_) return;
    origin_ = now + countdown - floor_;  // à now + countdown, song == floor_
    paused_ = false;
  }

  double GameClock::song(double t) const {
    return paused_ ? floor_ : std::max(floor_, t - origin_);
  }

  double GameClock::countdown(double now) const {
    return paused_ ? 0.0 : std::max(0.0, floor_ - (now - origin_));
  }

  void GameSession::onTracking(bool found, bool calibrated, double t) {
    if (found) {
      if (!found_) foundSince_ = t;
      lastFound_ = t;
    }
    found_ = found;
    calibrated_ = calibrated;
  }

  double GameSession::songTime(double now) const {
    if (phase_ == WaitSheet || phase_ == Calibrate) return -leadIn;
    return clock_.song(now);
  }

  void GameSession::update(double now) {
    switch (phase_) {
      case WaitSheet:
        if (found_) phase_ = Calibrate;
        break;

      case Calibrate:
        if (!found_ && now - lastFound_ > lostDelay) {
          phase_ = WaitSheet;
        } else if (found_ && calibrated_) {
          if (gated_) {
            if (startAt_ < 0.0 || now < startAt_) break;  // attend l'adversaire
            clock_.start(startAt_, leadIn);               // même instant pour les deux
          } else {
            clock_.start(now, leadIn);
          }
          phase_ = Play;
        }
        break;

      case Play: {
        if (clock_.countdown(now) > 0.0) break;

        // Les Miss ne tombent que jusqu'à la dernière image analysée : un tap daté du
        // passé arrive toujours avant. Feuille absente : on s'arrête à la dernière vue.
        const double judgeTime = clock_.song(std::min(now, lastFound_)) - latency_;
        const bool heldNow[4] = {held(0), held(1), held(2), held(3)};
        game_.syncHeld(heldNow, judgeTime);
        game_.update(judgeTime);

        if (game_.failed()) {
          clock_.pauseAt(now);
          phase_ = Failed;
        } else if (game_.finished() &&
                   clock_.song(now) > game_.endTime() + endDelay) {
          clock_.pauseAt(now);
          phase_ = Finished;
        } else if (now - lastFound_ > lostDelay) {
          clock_.pauseAt(lastFound_);  // rembobine : rien n'est perdu
          phase_ = Lost;
        }
        break;
      }

      case Lost:
        if (found_ && lastFound_ - foundSince_ >= foundDelay) {
          clock_.resume(now, resumeCountdown);
          phase_ = Play;
        }
        break;

      case Paused:
      case Finished:
      case Failed:
        break;
    }
  }

  void GameSession::tap(int dir, double time, double latency, Source source) {
    if (dir < 0 || dir > 3) return;
    heldBy_[source][dir] = true;
    if (phase_ != Play || !clock_.running(time)) return;
    game_.tap(dir, clock_.song(time) - latency);
  }

  void GameSession::release(int dir, double time, double latency, Source source) {
    if (dir < 0 || dir > 3) return;
    heldBy_[source][dir] = false;
    if (held(dir) || phase_ != Play || !clock_.running(time)) return;
    // Relâchée parce que la feuille a disparu : on date de la dernière image vue.
    if (source == Tilt && !found_) time = std::min(time, lastFound_);
    game_.release(dir, clock_.song(time) - latency);
  }

  void GameSession::togglePause(double now) {
    if (phase_ == Play) {
      clock_.pauseAt(now);
      phase_ = Paused;
    } else if (phase_ == Paused) {
      clock_.resume(now, resumeCountdown);
      phase_ = Play;
    }
  }

  void GameSession::restart() {
    game_.reset();
    clock_ = GameClock();
    phase_ = WaitSheet;
    startAt_ = -1.0;
  }

}
