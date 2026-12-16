#include "pose/tilt.hpp"

#include <algorithm>
#include <cmath>

#include "cv_compat.hpp"  // calib3d (OpenCV 4) ou 3d/geometry (OpenCV 5)

namespace reva {

  namespace {

    constexpr double RAD2DEG = 180.0 / CV_PI;

    double smoothingFactor(double cutoffHz, double dt) {
      const double r = 2.0 * CV_PI * cutoffHz * dt;
      return r / (r + 1.0);
    }

    double asinDeg(double v) {
      return std::asin(std::max(-1.0, std::min(1.0, v))) * RAD2DEG;
    }

  }

  double OneEuroFilter::filter(double x, double dt) {
    if (!init_) {
      init_ = true;
      x_ = x;
      dx_ = 0.0;
      return x_;
    }
    if (dt <= 0.0) return x_;
    const double ad = smoothingFactor(dCutoff_, dt);
    dx_ += ad * ((x - x_) / dt - dx_);
    const double a = smoothingFactor(minCutoff_ + beta_ * std::fabs(dx_), dt);
    x_ += a * (x - x_);
    return x_;
  }

  void TiltDetector::update(const cv::Mat& rvec, double t) {
    cv::Mat R;
    cv::Rodrigues(rvec, R);
    // Seule la normale de la feuille (colonne Z, vers la caméra) compte : le tilt ne
    // dépend ni de la numérotation des coins ni de la rotation dans le plan.
    const cv::Vec3d n(R.at<double>(0, 2), R.at<double>(1, 2), R.at<double>(2, 2));

    if (!calibrated_) {
      calibrate(n, t);
      return;
    }

    // Trou de détection : ne pas lisser avec un état périmé.
    if (hasLast_ && t - lastT_ > p_.lostSec) {
      filterRight_.reset();
      filterUp_.reset();
      hasLast_ = false;
      release(lastT_);
    }

    // Bord droit qui s'éloigne : la normale part vers la droite de l'image (+X).
    // Bord haut qui s'éloigne : elle part vers le haut de l'image (-Y).
    const double prevRight = tiltRight_, prevUp = tiltUp_, prevT = lastT_;
    const bool hadLast = hasLast_;
    const double dt = hadLast ? t - lastT_ : 0.0;
    tiltRight_ = filterRight_.filter(signX_ * asinDeg(n.dot(axisRight_)), dt);
    tiltUp_ = filterUp_.filter(signY_ * asinDeg(n.dot(axisUp_)), dt);
    hasLast_ = true;
    lastT_ = t;

    updateActive(t, hadLast ? prevRight : tiltRight_, hadLast ? prevUp : tiltUp_,
                 hadLast ? prevT : t, p_.leadSec);
  }

  void TiltDetector::feed(double rightDeg, double upDeg, double t) {
    calibrated_ = true;
    const double prevRight = hasLast_ ? tiltRight_ : rightDeg;
    const double prevUp = hasLast_ ? tiltUp_ : upDeg;
    const double prevT = hasLast_ ? lastT_ : t;
    tiltRight_ = rightDeg;
    tiltUp_ = upDeg;
    hasLast_ = true;
    lastT_ = t;
    updateActive(t, prevRight, prevUp, prevT, 0.0);  // pas de retard caméra à compenser
  }

  void TiltDetector::lost(double t) {
    if (!calibrated_) calibrating_ = false;  // l'immobilité doit être observée en continu
    if (hasLast_ && t - lastT_ > p_.lostSec) {
      release(t);
      tiltRight_ = tiltUp_ = 0.0;
      hasLast_ = false;
      filterRight_.reset();
      filterUp_.reset();
    }
  }

  void TiltDetector::recalibrate() {
    calibrated_ = calibrating_ = false;
    hasLast_ = false;
    tiltRight_ = tiltUp_ = 0.0;
    release(lastT_);
    filterRight_.reset();
    filterUp_.reset();
  }

  double TiltDetector::calibrationProgress() const {
    if (calibrated_) return 1.0;
    if (!calibrating_) return 0.0;
    return std::min(1.0, (calibLast_ - calibStart_) / p_.calibSec);
  }

  void TiltDetector::calibrate(const cv::Vec3d& n, double t) {
    const bool moved = calibrating_ &&
        n.dot(cv::normalize(calibSum_)) < std::cos(p_.calibSpreadDeg / RAD2DEG);
    if (!calibrating_ || moved) {
      calibrating_ = true;
      calibStart_ = t;
      calibSum_ = cv::Vec3d(0, 0, 0);
    }
    calibSum_ += n;
    calibLast_ = t;
    if (t - calibStart_ < p_.calibSec) return;

    // Base orthonormée du plan neutre, alignée sur la droite et le haut de l'IMAGE.
    const cv::Vec3d n0 = cv::normalize(calibSum_);
    const cv::Vec3d camRight(1, 0, 0);
    axisRight_ = cv::normalize(camRight - n0 * n0.dot(camRight));
    axisUp_ = n0.cross(axisRight_);  // n0 ~ (0,0,-1), right ~ (1,0,0) -> (0,-1,0) = haut
    calibrated_ = true;
    calibrating_ = false;
  }

  double TiltDetector::component(int dir, double right, double up) {
    switch (dir) {
      case 0: return up;
      case 1: return -up;
      case 2: return -right;
      case 3: return right;
    }
    return 0.0;
  }

  void TiltDetector::release(double t) {
    if (activeDir_ < 0) return;
    taps_.push_back({activeDir_, std::max(t, pressTime_), false});  // jamais avant l'appui
    activeDir_ = -1;
  }

  void TiltDetector::updateActive(double t, double prevRight, double prevUp, double prevT,
                                  double leadSec) {
    if (activeDir_ >= 0) {
      const double c = component(activeDir_, tiltRight_, tiltUp_);
      const double prev = component(activeDir_, prevRight, prevUp);
      if (c >= p_.exitDeg) pending_ = false;
      // Appui anticipé : on est encore sous exitDeg, on ne relâche que si le geste
      // s'arrête ou repart en arrière.
      const bool stillRising = pending_ && c > prev;
      if (c < p_.exitDeg && !stillRising) {
        const bool crossed = prev > p_.exitDeg && prev - c > 1e-9;
        release(crossed ? prevT + (t - prevT) * (prev - p_.exitDeg) / (prev - c) : t);
      }
    }

    for (int d = 0; d < 4; ++d) {
      if (d == activeDir_) continue;
      const double c = component(d, tiltRight_, tiltUp_);
      const double other = d < 2 ? std::fabs(tiltRight_) : std::fabs(tiltUp_);
      if (c < p_.dominance * other) continue;

      const double prev = component(d, prevRight, prevUp);
      const double speed = t > prevT ? (c - prev) / (t - prevT) : 0.0;
      const bool crossed = c > p_.enterDeg;
      const bool imminent = !crossed && leadSec > 0.0 && c > p_.leadFloorDeg &&
          speed > p_.leadMinSpeed && c + speed * leadSec > p_.enterDeg;
      if (!crossed && !imminent) continue;

      // L'appui est daté du franchissement du seuil, pour que le jugement ne change pas :
      // interpolé entre les deux frames s'il a eu lieu, extrapolé s'il est anticipé.
      double tapT = t;
      if (imminent)
        tapT = t + (p_.enterDeg - c) / speed;
      else if (prev < p_.enterDeg && c - prev > 1e-9)
        tapT = prevT + (t - prevT) * (p_.enterDeg - prev) / (c - prev);
      release(tapT);  // passage direct d'une direction à une autre
      activeDir_ = d;
      pressTime_ = tapT;
      pending_ = imminent && c < p_.exitDeg;
      taps_.push_back({d, tapT, true});
      break;
    }
  }

  std::vector<TapEvent> TiltDetector::takeTaps() {
    std::vector<TapEvent> out;
    out.swap(taps_);
    return out;
  }

  double TiltDetector::angleDeg() const {
    return std::atan2(tiltRight_, tiltUp_) * RAD2DEG;
  }

  double TiltDetector::magnitude() const {
    return std::hypot(tiltRight_, tiltUp_);
  }

}
