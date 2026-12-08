/**
 * @file game.hpp
 * @brief Logique du jeu de rythme (notes, jugements, score, PV), indépendante du rendu.
 */
#ifndef GAME_HPP
#define GAME_HPP

#include <vector>

namespace reva {

  /// Jugement d'une note, du meilleur au pire (fenêtres : RhythmGame::perfectWindow...).
  enum Judgement { Perfect, Great, Good, Bad, Miss };

  /// Un jugement, dans l'ordre chronologique. Sert à journaliser les parties pour
  /// entraîner l'IA (une ligne par note dans events.csv, voir game/dataset.hpp).
  struct NoteEvent {
    double time = 0.0;       ///< temps musical du jugement (s)
    int note = -1;           ///< index de la note dans la map
    int dir = -1;            ///< direction de la note (0=up..3=right)
    Judgement judgement = Miss;
    double error = 0.0;      ///< écart signé tap - note (s), négatif = en avance
    bool tail = false;       ///< vrai pour la queue d'une note longue
  };

  /// Note de la map.
  /// Directions : 0=up, 1=down, 2=left, 3=right.
  /// Dans le jeu 1K à inclinaison, dir désigne le CÔTÉ D'OÙ VIENT la note, donc
  /// la direction dans laquelle il faut pencher la feuille. Même ordre que le JSON.
  struct Note {
    double hitTime;  ///< secondes depuis le début de la map
    int dir;         ///< 0..3 (côté d'où vient la note / direction d'inclinaison)
    bool judged;     ///< note terminée (pour une longue : tête ET queue)

    /// Note longue (hold) : endTime > hitTime.
    double endTime = 0.0;
    bool holding = false;      ///< tête touchée, queue pas encore jugée
    double releasedAt = -1.0;  ///< date du relâchement en cours, -1 si tenue
    bool isHold() const { return endTime > hitTime; }
  };

  /// Logique pure du jeu de rythme, sans OpenGL.
  class RhythmGame {
    public:
      /// Position : il suffit d'être penché du bon côté quand la note arrive.
      /// Tap : il faut entrer dans la direction au bon moment, puis revenir au neutre.
      enum Mode { Position, Tap };

      RhythmGame(std::vector<Note> notes, double approachSec = 1.5, Mode mode = Position);

      Mode mode() const { return mode_; }
      void setMode(Mode m) { mode_ = m; reset(); }

      void reset();                       ///< remet score/combo/hp et dé-juge les notes
      void update(double nowSec);         ///< avance le temps, déclenche les Miss
      void tap(int dir, double nowSec);   ///< début d'appui (Tap : juge la note la plus proche)
      void release(int dir, double nowSec);  ///< fin d'appui
      /// Réaligne l'état des directions (holds, mode Position) sur l'état réel.
      void syncHeld(const bool held[4], double nowSec);

      int score() const { return score_; }
      int combo() const { return combo_; }
      int maxCombo() const { return maxCombo_; }
      int hp() const { return hp_; }
      bool failed() const { return hp_ <= 0; }
      bool finished() const;
      double endTime() const;             ///< date de la dernière note
      double meanErrorMs() const;         ///< >0 : en retard. Sert à régler la latence
      double accuracy() const;            ///< pourcentage 0..100
      int count(Judgement j) const { return counts_[j]; }
      double approach() const { return approach_; }
      const std::vector<Note>& notes() const { return notes_; }

      /// Dernier jugement, pour l'affichage temporaire côté rendu.
      bool hasJudgement() const { return hasJudgement_; }
      Judgement lastJudgement() const { return lastJudgement_; }
      double lastJudgementTime() const { return lastJudgementTime_; }
      int lastJudgementDir() const { return lastJudgementDir_; }
      /// Nombre total de jugements depuis le début (sert à repérer les nouveaux).
      int judgedCount() const { return judgedCount_; }

      /// Récupère et vide les jugements accumulés depuis le dernier appel.
      std::vector<NoteEvent> takeNoteEvents();

      /// Fenêtres de timing (secondes).
      static constexpr double perfectWindow = 0.050;
      static constexpr double greatWindow = 0.100;
      static constexpr double goodWindow = 0.150;
      static constexpr double badWindow = 0.200;
      /// Holds : relâcher puis reprendre dans ce délai ne casse pas la note.
      static constexpr double holdGrace = 0.150;
      /// Fenêtres élargies à la queue (comme osu!mania) ; tenir trop longtemps est permis.
      static constexpr double tailLeniency = 1.5;

    private:
      void applyJudgement(Judgement j, double nowSec, int dir, bool affectHp,
                          int noteIndex, double errorSec, bool tail);

      void hit(Note& n, int index, double dt, double nowSec);

      std::vector<Note> notes_;
      double approach_;
      Mode mode_;
      bool held_[4] = {};  ///< mode Position : directions actuellement tenues
      int score_ = 0;
      int combo_ = 0;
      int maxCombo_ = 0;
      int hp_ = 100;
      int counts_[5] = {0, 0, 0, 0, 0};
      int judgedCount_ = 0;
      double errorSum_ = 0.0;
      int errorCount_ = 0;
      bool hasJudgement_ = false;
      Judgement lastJudgement_ = Miss;
      double lastJudgementTime_ = -1.0;
      int lastJudgementDir_ = -1;
      std::vector<NoteEvent> events_;  ///< jugements depuis le dernier takeNoteEvents()
  };

}

#endif // GAME_HPP
