#ifndef TILT_HPP
#define TILT_HPP

#include <opencv2/core.hpp>

namespace reva {

  // Détecte l'inclinaison de la feuille à partir de sa rotation (rvec).
  // La feuille est tenue face à la caméra : "pencher" = repousser un bord,
  // donc le bord correspondant s'éloigne de la caméra.
  class TiltDetector {
    public:
      static constexpr double defaultThresholdDeg = 10.0;
      static constexpr double defaultDominance = 1.5;

      TiltDetector(double thresholdDeg = defaultThresholdDeg,
                   double dominance = defaultDominance);

      // Met à jour les angles. À n'appeler que si la feuille est détectée
      // (sinon on garde la dernière inclinaison : "freeze").
      void update(const cv::Mat& rvec);

      // Angles signés en degrés (voir les conventions dans tilt.cpp).
      double angleRight() const { return tiltRight_; }
      double angleUp() const { return tiltUp_; }

      // Orientation continue : 0° = vers le haut, 90° = vers la droite (horaire positif).
      double angleDeg() const;
      double magnitude() const;

      // Une direction est active si sa composante dépasse le seuil ET domine
      // nettement l'autre composante (évite les diagonales ambiguës).
      bool active(int dir) const;

      // Transition montante : vrai UNE seule fois quand la direction devient active.
      bool tap(int dir);

    private:
      void updateActive();

      double tiltRight_ = 0.0;
      double tiltUp_ = 0.0;
      double threshold_;
      double dominance_;
      bool active_[4] = {false, false, false, false};
      bool tapPending_[4] = {false, false, false, false};
  };

}

#endif // TILT_HPP
