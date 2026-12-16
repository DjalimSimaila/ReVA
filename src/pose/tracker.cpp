#include "pose/tracker.hpp"

#include <algorithm>
#include <opencv2/imgproc.hpp>

#include "config.hpp"
#include "vision/utils.hpp"

namespace reva {

  namespace {
    using config::FORGET_SEC;          // feuille perdue : on oublie les coins
    using config::SHEET_DOUBT_FRAMES;  // frames avant de changer portrait/paysage
    using config::SHEET_DOUBT_PX;
  }

  SheetTracker::SheetTracker(VisionProcessor& vision)
      : vision_(vision), predictors_(4) {
    const cv::Size s = vision.getFrameSize();
    seed_ = cv::Point(s.width / 2, s.height / 2);
  }

  void SheetTracker::recalibrate() {
    tilt_.recalibrate();
    smoother_.reset();
    sheetKnown_ = false;
  }

  TrackResult SheetTracker::process(const cv::Mat& frame, double t) {
    TrackResult res;
    res.frame = frame;
    res.time = t;

    // Feuille perdue depuis un moment : repartir de l'ordre écran et du centre.
    if (lastFound_ >= 0.0 && t - lastFound_ > FORGET_SEC) {
      smoother_.reset();
      sheetKnown_ = false;
      seed_ = cv::Point(frame.cols / 2, frame.rows / 2);
      lastFound_ = -1.0;
    }

    res.mask = vision_.getPaperMask(frame, seed_, config::GROW_SATURATION_TOL, config::GROW_STEP);
    res.quad = vision_.getPaperQuad(vision_.getPaperContours(res.mask));

    if (res.quad.size() == 4) {
      const bool hadPrev = smoother_.hasPreviousCorners();
      bool newSheet = false;
      std::vector<cv::Point2f> corners =
          smoother_.orderContinuously(orderCorners(res.quad), &newSheet);
      if (newSheet || !hadPrev) {
        for (auto& p : predictors_) p.reset();
        sheetKnown_ = false;
      }

      seed_ = (corners[0] + corners[2]) * 0.5f;

      res.predicted.resize(4);
      for (int i = 0; i < 4; ++i) {
        const cv::Point2f predicted = predictors_[i].predict();
        res.predicted[i] = (newSheet || !hadPrev) ? corners[i] : predicted;
        predictors_[i].correct(cv::Mat(cv::Matx<float,2,1>(corners[i].x, corners[i].y)));
      }

      cv::cornerSubPix(toGrayScale(frame), corners, cv::Size(5, 5), cv::Size(-1, -1),
          cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::COUNT, 30, 0.01));
      smoother_.setPreviousCorners(corners);
      res.corners = corners;

      // Portrait/paysage : choisi une fois, puis conservé (les coins gardent leur
      // numérotation physique). On ne revient dessus que si c'est durablement faux.
      const CameraParams& cam = vision_.getCameraParams();
      double bestErr = 0.0, otherErr = 0.0;
      const SheetFrame best = chooseSheetFrame(corners, cam, &bestErr, &otherErr);
      if (!sheetKnown_) {
        sheet_ = best;
        sheetKnown_ = true;
        sheetDoubt_ = 0;
      } else if (best.w != sheet_.w && otherErr > 2.0 * bestErr + SHEET_DOUBT_PX) {
        if (++sheetDoubt_ >= SHEET_DOUBT_FRAMES) {
          sheet_ = best;
          sheetDoubt_ = 0;
        }
      } else {
        sheetDoubt_ = 0;
      }

      cv::Mat rvecRaw, tvecRaw;
      res.found = estimatePose(corners, cam, rvecRaw, tvecRaw, &res.reprojErr,
                               smoother_.previousRvec(), smoother_.previousTvec(), sheet_);
      if (res.found) {
        const double dt = lastFound_ >= 0.0 ? t - lastFound_ : 1.0 / 30.0;
        smoother_.smooth(rvecRaw, tvecRaw, res.rvec, res.tvec, std::max(dt, 1e-3));
        lastFound_ = t;
        // Pose BRUTE : le One Euro lisse déjà, deux filtres ajouteraient du retard.
        if (smoother_.rejectedCount() == 0) tilt_.update(rvecRaw, t);
        else tilt_.lost(t);
      }
    }
    if (!res.found) {
      smoother_.markLost();
      tilt_.lost(t);
    }

    res.sheet = sheet_;
    res.seed = seed_;
    res.tilt = tilt_;
    return res;
  }

}
