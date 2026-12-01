#include "pose/tilt.hpp"

#include <cmath>

#if CV_VERSION_MAJOR >= 5
#include <opencv2/3d.hpp>
#else
#include <opencv2/calib3d.hpp>
#endif

namespace {

  // === Convention de signes (feuille tenue face à la caméra) ===
  // "Pencher" = repousser un bord, donc ce bord s'éloigne de la caméra.
  // Vue MIROIR : le bord droit à l'écran = le bord droit du joueur.
  // Repère feuille ALIGNÉ ÉCRAN (voir orderCorners) : ex ~ droite de l'image,
  // ey ~ haut de l'image. Les axes sont les colonnes de R.
  // tiltRight = -asin(ex.z) : bord droit qui s'éloigne => positif.
  // tiltUp    = +asin(ey.z) : haut de la feuille (écran) qui s'éloigne => positif.
  // Inverser ces deux constantes si la sensation est contraire au test réel.
  constexpr double TILT_SIGN_X = -1.0;
  constexpr double TILT_SIGN_Y = +1.0;

  double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
  }

}

namespace reva {

  // Directions : 0 = up, 1 = down, 2 = left, 3 = right (même ordre que les maps).
  TiltDetector::TiltDetector(double thresholdDeg, double dominance)
      : threshold_(thresholdDeg), dominance_(dominance) {}

  void TiltDetector::update(const cv::Mat& rvec) {
    cv::Mat R;
    cv::Rodrigues(rvec, R);

    // ex = R * (1,0,0) : sa composante Z est R(2,0).
    // ey = R * (0,1,0) : sa composante Z est R(2,1).
    const double exz = clampd(R.at<double>(2, 0), -1.0, 1.0);
    const double eyz = clampd(R.at<double>(2, 1), -1.0, 1.0);

    const double rad2deg = 180.0 / CV_PI;
    tiltRight_ = TILT_SIGN_X * std::asin(exz) * rad2deg;
    tiltUp_ = TILT_SIGN_Y * std::asin(eyz) * rad2deg;

    updateActive();
  }

  void TiltDetector::updateActive() {
    const double ax = tiltRight_;
    const double ay = tiltUp_;
    const double fax = std::fabs(ax);
    const double fay = std::fabs(ay);

    const bool was[4] = {active_[0], active_[1], active_[2], active_[3]};

    // Une seule composante doit dominer : |dominante| >= dominance * |autre|.
    active_[0] = ay > threshold_ && ay >= dominance_ * fax;
    active_[1] = -ay > threshold_ && -ay >= dominance_ * fax;
    active_[2] = -ax > threshold_ && -ax >= dominance_ * fay;
    active_[3] = ax > threshold_ && ax >= dominance_ * fay;

    // Front montant -> un tap en attente par direction.
    for (int d = 0; d < 4; ++d)
      if (active_[d] && !was[d]) tapPending_[d] = true;
  }

  bool TiltDetector::active(int dir) const {
    return dir >= 0 && dir < 4 ? active_[dir] : false;
  }

  bool TiltDetector::tap(int dir) {
    if (dir < 0 || dir > 3) return false;
    const bool pending = tapPending_[dir];
    tapPending_[dir] = false;
    return pending;
  }

  double TiltDetector::angleDeg() const {
    // 0° = penche vers le haut, +90° = vers la droite (horaire positif).
    return std::atan2(tiltRight_, tiltUp_) * 180.0 / CV_PI;
  }

  double TiltDetector::magnitude() const {
    return std::hypot(tiltRight_, tiltUp_);
  }

}
