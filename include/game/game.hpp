#ifndef GAME_HPP
#define GAME_HPP

#include <vector>

namespace reva {

  // Directions : 0=up, 1=down, 2=left, 3=right.
  // Dans le jeu 1K à inclinaison, dir désigne le CÔTÉ D'OÙ VIENT la note, donc
  // la direction dans laquelle il faut pencher la feuille. Même ordre que le JSON.
  enum Judgement { Perfect, Great, Good, Bad, Miss };

  struct Note {
    double hitTime;  // secondes depuis le début de la map
    int dir;         // 0..3 (côté d'où vient la note / direction d'inclinaison)
    bool judged;
  };

  // Logique pure du jeu de rythme, sans OpenGL.
  class RhythmGame {
    public:
      RhythmGame(std::vector<Note> notes, double approachSec = 1.5);

      void reset();                       // remet score/combo/hp et dé-juge les notes
      void update(double nowSec);         // avance le temps, déclenche les Miss
      void tap(int dir, double nowSec);   // juge la note la plus proche de cette direction

      int score() const { return score_; }
      int combo() const { return combo_; }
      int maxCombo() const { return maxCombo_; }
      int hp() const { return hp_; }
      bool failed() const { return hp_ <= 0; }
      double accuracy() const;            // pourcentage 0..100
      int count(Judgement j) const { return counts_[j]; }
      double approach() const { return approach_; }
      const std::vector<Note>& notes() const { return notes_; }

      // Dernier jugement, pour l'affichage temporaire côté rendu.
      bool hasJudgement() const { return hasJudgement_; }
      Judgement lastJudgement() const { return lastJudgement_; }
      double lastJudgementTime() const { return lastJudgementTime_; }

      // Fenêtres de timing (secondes).
      static constexpr double perfectWindow = 0.050;
      static constexpr double greatWindow = 0.100;
      static constexpr double goodWindow = 0.150;
      static constexpr double badWindow = 0.200;

    private:
      void applyJudgement(Judgement j, double nowSec);

      std::vector<Note> notes_;
      double approach_;
      int score_ = 0;
      int combo_ = 0;
      int maxCombo_ = 0;
      int hp_ = 100;
      int counts_[5] = {0, 0, 0, 0, 0};
      int judgedCount_ = 0;
      bool hasJudgement_ = false;
      Judgement lastJudgement_ = Miss;
      double lastJudgementTime_ = -1.0;
  };

}

#endif // GAME_HPP
