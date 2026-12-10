/**
 * @file session.hpp
 * @brief Horloge de jeu (pause, décompte) et déroulement d'une partie.
 */
#ifndef SESSION_HPP
#define SESSION_HPP

#include "game/game.hpp"

namespace reva {

  /// Horloge de la musique, pausable. Toutes les dates sont en secondes monotones.
  class GameClock {
    public:
      void start(double now, double leadIn);      ///< temps musical = -leadIn à now
      void pauseAt(double t);                     ///< gèle (t peut être dans le passé)
      void resume(double now, double countdown);  ///< repart après un décompte
      double song(double t) const;
      bool paused() const { return paused_; }
      /// Vrai si le temps avance (ni pause ni décompte de reprise).
      bool running(double now) const { return !paused_ && now - origin_ >= floor_; }
      double countdown(double now) const;         ///< secondes avant la reprise, sinon 0

    private:
      double origin_ = 0.0, floor_ = 0.0;
      bool paused_ = true;
  };

  /// Déroulement d'une partie, sans OpenGL ni OpenCV.
  class GameSession {
    public:
      enum Phase { WaitSheet, Calibrate, Play, Paused, Lost, Finished, Failed };

      enum Source { Tilt, Keyboard, Ai };

      static constexpr double leadIn = 2.0;        ///< avant le temps 0 de la map
      static constexpr double resumeCountdown = 1.5;
      static constexpr double lostDelay = 0.5;     ///< feuille absente -> pause auto
      static constexpr double foundDelay = 0.5;    ///< feuille stable -> reprise
      static constexpr double endDelay = 1.0;

      explicit GameSession(RhythmGame& game) : game_(game) {}

      /// Nouvelle image analysée.
      void onTracking(bool found, bool calibrated, double captureTime);
      /// À chaque image rendue.
      void update(double now);
      /// Tap daté (horloge monotone). latency : retard d'entrée à compenser (s).
      void tap(int dir, double time, double latency, Source source);
      void release(int dir, double time, double latency, Source source);

      void togglePause(double now);
      void restart();

      /// Duel : la partie ne démarre qu'à la date convenue avec l'adversaire (startAt,
      /// horloge monotone) ; avant, la session reste calibrée et attend au portillon.
      void setGated(bool gated) { gated_ = gated; }
      void setStartAt(double t) { startAt_ = t; }
      /// Vrai quand tout est prêt (feuille vue, calibrée) et que seul le départ manque.
      bool waitingAtGate() const { return gated_ && phase_ == Calibrate && found_ && calibrated_; }
      double startAt() const { return startAt_; }

      Phase phase() const { return phase_; }
      const GameClock& clock() const { return clock_; }
      double songTime(double now) const;
      void setLatency(double sec) { latency_ = sec; }

    private:
      bool held(int dir) const {
        return heldBy_[Tilt][dir] || heldBy_[Keyboard][dir] || heldBy_[Ai][dir];
      }

      RhythmGame& game_;
      /// Suivi même en pause : sert à savoir, à la reprise, si un hold est encore tenu.
      bool heldBy_[3][4] = {};
      GameClock clock_;
      Phase phase_ = WaitSheet;
      bool found_ = false, calibrated_ = false;
      double lastFound_ = 0.0;     ///< dernière image avec la feuille
      double foundSince_ = 0.0;    ///< début de la détection continue
      double latency_ = 0.0;
      bool gated_ = false;
      double startAt_ = -1.0;  ///< départ commun, -1 : pas encore convenu
  };

}

#endif // SESSION_HPP
