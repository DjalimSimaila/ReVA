/**
 * @file tilt.hpp
 * @brief Mesure de l'inclinaison de la feuille et détection des directions (taps).
 */
#ifndef TILT_HPP
#define TILT_HPP

#include <opencv2/core.hpp>
#include <vector>

namespace reva {

  /// Filtre One Euro : lisse beaucoup à l'arrêt, peu en mouvement (faible latence).
  /// Dépend du temps réel, donc indépendant du framerate.
  class OneEuroFilter {
    public:
      OneEuroFilter(double minCutoffHz = 2.0, double beta = 0.08, double dCutoffHz = 3.0)
          : minCutoff_(minCutoffHz), beta_(beta), dCutoff_(dCutoffHz) {}
      double filter(double x, double dt);
      void reset() { init_ = false; }

    private:
      double minCutoff_, beta_, dCutoff_;
      bool init_ = false;
      double x_ = 0.0, dx_ = 0.0;
  };

  /// Appui ou relâchement d'inclinaison, daté sur l'horloge de capture (secondes).
  struct TapEvent {
    int dir;      ///< 0 = up, 1 = down, 2 = left, 3 = right
    double time;
    bool press = true;  ///< false : relâchement
  };

  /// Inclinaison de la feuille par rapport à une position NEUTRE, mesurée au début en
  /// tenant la feuille immobile. "Pencher" = repousser un bord : il s'éloigne de la caméra.
  class TiltDetector {
    public:
      struct Params {
        double enterDeg = 10.0;      ///< seuil d'activation
        double exitDeg = 6.0;        ///< seuil de relâchement (hystérésis)
        double dominance = 1.5;      ///< l'axe actif doit dominer l'autre
        double calibSec = 0.8;       ///< durée d'immobilité pour mesurer le neutre
        double calibSpreadDeg = 8.0; ///< au-delà, la feuille a bougé : on recommence
        double lostSec = 0.3;        ///< sans détection : on relâche la direction
        /// Anticipation (caméra seulement) : l'appui part dès que, à la vitesse actuelle,
        /// le seuil serait franchi dans moins de leadSec. Compense le retard du retour
        /// son/image. 0 : désactivée.
        double leadSec = 0.080;
        double leadMinSpeed = 40.0;  ///< deg/s : en dessous (tremblement), pas d'anticipation
        double leadFloorDeg = 3.0;   ///< angle minimal pour anticiper
      };

      TiltDetector() = default;
      explicit TiltDetector(const Params& params) : p_(params) {}

      /// Nouvelle pose, à l'instant t (secondes, horloge de capture).
      void update(const cv::Mat& rvec, double t);
      /// Frame sans pose exploitable.
      void lost(double t);

      /// Oublie le neutre : la prochaine feuille immobile en définit un nouveau.
      void recalibrate();
      bool calibrated() const { return calibrated_; }
      double calibrationProgress() const;

      /// Angles signés en degrés, relatifs au neutre.
      double angleRight() const { return tiltRight_; }
      double angleUp() const { return tiltUp_; }
      /// Orientation continue : 0° = vers le haut, 90° = vers la droite (horaire positif).
      double angleDeg() const;
      double magnitude() const;

      /// Inclinaison déjà connue (IA, simulation) : pas de caméra, de neutre ni de filtre ;
      /// mêmes seuils et même hystérésis que pour la feuille. t en secondes.
      void feed(double rightDeg, double upDeg, double t);

      /// Une seule direction active à la fois (-1 : aucune).
      int activeDir() const { return activeDir_; }
      bool active(int dir) const { return dir >= 0 && dir == activeDir_; }

      /// Récupère et vide les appuis / relâchements en attente.
      std::vector<TapEvent> takeTaps();

      /// Inverse un axe si la sensation est contraire au geste réel.
      void flipX() { signX_ = -signX_; }
      void flipY() { signY_ = -signY_; }

    private:
      void calibrate(const cv::Vec3d& normal, double t);
      void updateActive(double t, double prevRight, double prevUp, double prevT, double leadSec);
      void release(double t);  ///< relâche la direction active, s'il y en a une
      static double component(int dir, double right, double up);

      Params p_;
      double signX_ = 1.0, signY_ = 1.0;

      bool calibrated_ = false;
      bool calibrating_ = false;
      double calibStart_ = 0.0, calibLast_ = 0.0;
      cv::Vec3d calibSum_ = cv::Vec3d(0, 0, 0);
      cv::Vec3d axisRight_, axisUp_;  ///< base du neutre, en repère caméra

      OneEuroFilter filterRight_, filterUp_;
      bool hasLast_ = false;
      double lastT_ = 0.0;
      double tiltRight_ = 0.0, tiltUp_ = 0.0;
      int activeDir_ = -1;
      double pressTime_ = 0.0;  ///< date du dernier appui (peut être anticipée)
      bool pending_ = false;    ///< appui anticipé, seuil de relâchement pas encore atteint
      std::vector<TapEvent> taps_;
  };

}

#endif // TILT_HPP
