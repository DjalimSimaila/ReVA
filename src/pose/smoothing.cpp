#include "pose/smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#if CV_VERSION_MAJOR >= 5
#include <opencv2/3d.hpp>
#else
#include <opencv2/calib3d.hpp>
#endif

namespace reva {

  namespace {

    double clampd(double v, double lo, double hi) {
      return v < lo ? lo : (v > hi ? hi : v);
    }

    double dot4(const cv::Vec4d& a, const cv::Vec4d& b) {
      return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    }

    cv::Vec4d normalizeQuat(const cv::Vec4d& q) {
      double n = std::sqrt(dot4(q, q));
      if (n < 1e-12) return cv::Vec4d(1.0, 0.0, 0.0, 0.0);
      return cv::Vec4d(q[0] / n, q[1] / n, q[2] / n, q[3] / n);
    }

    // rvec -> quaternion (w, x, y, z) en passant par Rodrigues.
    cv::Vec4d rvecToQuat(const cv::Mat& rvec) {
      cv::Mat R;
      cv::Rodrigues(rvec, R);
      const double r00 = R.at<double>(0, 0), r01 = R.at<double>(0, 1), r02 = R.at<double>(0, 2);
      const double r10 = R.at<double>(1, 0), r11 = R.at<double>(1, 1), r12 = R.at<double>(1, 2);
      const double r20 = R.at<double>(2, 0), r21 = R.at<double>(2, 1), r22 = R.at<double>(2, 2);

      cv::Vec4d q;
      const double trace = r00 + r11 + r22;
      if (trace > 0.0) {
        const double s = std::sqrt(trace + 1.0) * 2.0;
        q = cv::Vec4d(0.25 * s, (r21 - r12) / s, (r02 - r20) / s, (r10 - r01) / s);
      } else if (r00 > r11 && r00 > r22) {
        const double s = std::sqrt(1.0 + r00 - r11 - r22) * 2.0;
        q = cv::Vec4d((r21 - r12) / s, 0.25 * s, (r01 + r10) / s, (r02 + r20) / s);
      } else if (r11 > r22) {
        const double s = std::sqrt(1.0 + r11 - r00 - r22) * 2.0;
        q = cv::Vec4d((r02 - r20) / s, (r01 + r10) / s, 0.25 * s, (r12 + r21) / s);
      } else {
        const double s = std::sqrt(1.0 + r22 - r00 - r11) * 2.0;
        q = cv::Vec4d((r10 - r01) / s, (r02 + r20) / s, (r12 + r21) / s, 0.25 * s);
      }
      return normalizeQuat(q);
    }

    // quaternion (w, x, y, z) -> rvec en passant par Rodrigues.
    cv::Mat quatToRvec(const cv::Vec4d& qIn) {
      const cv::Vec4d q = normalizeQuat(qIn);
      const double w = q[0], x = q[1], y = q[2], z = q[3];

      cv::Mat R = (cv::Mat_<double>(3, 3) <<
          1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - w * z),       2.0 * (x * z + w * y),
          2.0 * (x * y + w * z),       1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - w * x),
          2.0 * (x * z - w * y),       2.0 * (y * z + w * x),       1.0 - 2.0 * (x * x + y * y));

      cv::Mat rvec;
      cv::Rodrigues(R, rvec);
      return rvec;
    }

    // Interpolation sphérique, en prenant le plus court chemin.
    cv::Vec4d slerp(const cv::Vec4d& aIn, cv::Vec4d b, double t) {
      const cv::Vec4d a = normalizeQuat(aIn);
      b = normalizeQuat(b);
      double d = dot4(a, b);
      if (d < 0.0) {
        b = cv::Vec4d(-b[0], -b[1], -b[2], -b[3]);
        d = -d;
      }
      d = clampd(d, -1.0, 1.0);

      if (d > 0.9995) {
        // Quaternions presque confondus : NLERP suffit et évite la division par sin(0).
        return normalizeQuat(cv::Vec4d(a[0] + t * (b[0] - a[0]),
                                       a[1] + t * (b[1] - a[1]),
                                       a[2] + t * (b[2] - a[2]),
                                       a[3] + t * (b[3] - a[3])));
      }

      const double theta0 = std::acos(d);
      const double sin0 = std::sin(theta0);
      const double s0 = std::sin((1.0 - t) * theta0) / sin0;
      const double s1 = std::sin(t * theta0) / sin0;
      return normalizeQuat(cv::Vec4d(s0 * a[0] + s1 * b[0],
                                     s0 * a[1] + s1 * b[1],
                                     s0 * a[2] + s1 * b[2],
                                     s0 * a[3] + s1 * b[3]));
    }

    // Angle (degrés) entre deux orientations.
    double quatAngleDeg(const cv::Vec4d& aIn, const cv::Vec4d& bIn) {
      const cv::Vec4d a = normalizeQuat(aIn);
      const cv::Vec4d b = normalizeQuat(bIn);
      const double d = clampd(std::fabs(dot4(a, b)), -1.0, 1.0);
      return 2.0 * std::acos(d) * 180.0 / CV_PI;
    }

  }

  PoseSmoother::PoseSmoother(double cornerThresholdRatio,
                             double translationTau,
                             double rotationTau,
                             double maxTranslationJump,
                             double maxAngleJumpDeg)
      : cornerThresholdRatio_(cornerThresholdRatio),
        translationTau_(translationTau),
        rotationTau_(rotationTau),
        maxTranslationJump_(maxTranslationJump),
        maxAngleJumpDeg_(maxAngleJumpDeg) {}

  std::vector<cv::Point2f> PoseSmoother::orderContinuously(
      const std::vector<cv::Point2f>& corners, bool* newSheet) {
    if (newSheet) *newSheet = false;
    if (corners.size() != 4) {
      resetPose();
      return corners;
    }

    // Premier passage : rien à comparer, on garde l'ordre géométrique d'orderCorners.
    if (prevCorners_.size() != 4) {
      resetPose();
      return corners;
    }

    // Seuil relatif à la taille du quad, indépendant de la distance à la caméra.
    const double diag = 0.5 * (cv::norm(corners[0] - corners[2]) +
                               cv::norm(corners[1] - corners[3]));

    // On n'essaie QUE les 4 permutations cycliques. Un miroir inverserait le sens
    // du contour et casserait la correspondance avec a4ObjectPoints (pose réfléchie).
    int bestShift = 0;
    double bestCost = std::numeric_limits<double>::max();
    for (int k = 0; k < 4; ++k) {
      double cost = 0.0;
      for (int i = 0; i < 4; ++i) {
        const cv::Point2f& c = corners[(i + k) % 4];
        const double dx = c.x - prevCorners_[i].x;
        const double dy = c.y - prevCorners_[i].y;
        cost += dx * dx + dy * dy;
      }
      if (cost < bestCost) {
        bestCost = cost;
        bestShift = k;
      }
    }

    // Écart RMS par coin : trop grand => nouvelle feuille (perdue puis retrouvée).
    // Garde-fou rotation : le seuil compare l'écart APRÈS alignement au meilleur offset
    // cyclique. Pour une A4 297x210 tournée de 90° dans la main, les coins physiques
    // bougent de ~257 mm, MAIS un autre coin arrive à ~61 mm de l'ancien : l'offset
    // choisi donne un RMS ~61 mm, sous 40 % de la diagonale (~145 mm). Le seuil ne
    // déclenche donc PAS de ré-ancrage sur une rotation 90° ; l'offset retenu retombe
    // sur l'ordre écran et le saut de pose est absorbé par l'escape hatch du smoother.
    // (Seuil à ajuster au test réel si besoin.)
    const double rms = std::sqrt(bestCost / 4.0);
    if (diag > 1e-6 && rms > cornerThresholdRatio_ * diag) {
      resetPose();
      if (newSheet) *newSheet = true;
      return corners;
    }

    std::vector<cv::Point2f> aligned(4);
    for (int i = 0; i < 4; ++i) aligned[i] = corners[(i + bestShift) % 4];
    return aligned;
  }

  void PoseSmoother::setPreviousCorners(const std::vector<cv::Point2f>& corners) {
    prevCorners_ = corners;
  }

  void PoseSmoother::smooth(const cv::Mat& rvecIn, const cv::Mat& tvecIn,
                            cv::Mat& rvecOut, cv::Mat& tvecOut, double dt) {
    cv::Mat tIn;
    tvecIn.convertTo(tIn, CV_64F);

    const cv::Vec4d qIn = rvecToQuat(rvecIn);

    // Pas de pose lissée valide (début, reset, ou frame précédente sans détection) :
    // on accepte la pose brute telle quelle, sans mélange avec un état périmé.
    if (!hasSmoothPose_ || !prevFrameFound_) {
      tvecSmooth_ = tIn.clone();
      quatSmooth_ = qIn;
      hasSmoothPose_ = true;
      prevFrameFound_ = true;
      rejectedCount_ = 0;
      tvecOut = tvecSmooth_.clone();
      rvecOut = quatToRvec(quatSmooth_);
      rvecSmooth_ = rvecOut.clone();
      return;
    }

    // Rejet d'aberration : on compare à la dernière pose ACCEPTÉE.
    const double dTrans = cv::norm(tIn - tvecSmooth_);
    const double dAngle = quatAngleDeg(qIn, quatSmooth_);
    if (dTrans > maxTranslationJump_ || dAngle > maxAngleJumpDeg_) {
      rejectedCount_++;

      // Escape hatch : au bout de N rejets consécutifs, on considère que ce n'est pas
      // une aberration isolée mais un vrai changement (autre solution du PnP, feuille
      // déplacée vite). On resynchronise translation ET quaternion sur la pose brute.
      if (rejectedCount_ >= maxConsecutiveRejections) {
        tvecSmooth_ = tIn.clone();
        quatSmooth_ = qIn;
        rejectedCount_ = 0;
        tvecOut = tvecSmooth_.clone();
        rvecOut = quatToRvec(quatSmooth_);
        rvecSmooth_ = rvecOut.clone();
        std::cerr << "PoseSmoother : resynchronisation sur la pose brute apres "
                  << maxConsecutiveRejections << " rejets consecutifs." << std::endl;
        return;
      }

      // Sinon : on garde la pose précédente et on NE lisse PAS avec l'aberration.
      tvecOut = tvecSmooth_.clone();
      rvecOut = quatToRvec(quatSmooth_);
      rvecSmooth_ = rvecOut.clone();
      return;
    }

    // Pose acceptée : translation EMA + rotation SLERP.
    rejectedCount_ = 0;
    const double aT = 1.0 - std::exp(-dt / translationTau_);
    const double aR = 1.0 - std::exp(-dt / rotationTau_);
    cv::addWeighted(tIn, aT, tvecSmooth_, 1.0 - aT, 0.0, tvecSmooth_);
    quatSmooth_ = slerp(quatSmooth_, qIn, aR);

    tvecOut = tvecSmooth_.clone();
    rvecOut = quatToRvec(quatSmooth_);
    rvecSmooth_ = rvecOut.clone();
  }

  void PoseSmoother::markLost() {
    // On garde l'état pour le rendu, mais la prochaine détection ne sera pas rejetée.
    prevFrameFound_ = false;
  }

  void PoseSmoother::resetPose() {
    hasSmoothPose_ = false;
    prevFrameFound_ = false;
    rejectedCount_ = 0;
    tvecSmooth_.release();
    rvecSmooth_.release();
    quatSmooth_ = cv::Vec4d(1.0, 0.0, 0.0, 0.0);
  }

}
