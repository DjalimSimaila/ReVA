/**
 * @file tracker.hpp
 * @brief Chaîne image -> feuille -> pose -> inclinaison, sans thread.
 */
#ifndef TRACKER_HPP
#define TRACKER_HPP

#include <opencv2/core.hpp>
#include <vector>

#include "pose/pose.hpp"
#include "pose/prediction.hpp"
#include "pose/smoothing.hpp"
#include "pose/tilt.hpp"
#include "vision/vision.hpp"

namespace reva {

  /// Tout ce qu'une image nous apprend.
  struct TrackResult {
    cv::Mat frame;         ///< image de travail (non annotée)
    cv::Mat mask;
    double time = 0.0;     ///< horodatage de capture (s)
    long frameId = -1;     ///< numéro d'image de la source (casque : X-Frame-Id)
    bool found = false;
    cv::Mat rvec, tvec;    ///< pose lissée (rendu)
    SheetFrame sheet;
    TiltDetector tilt;     ///< copie de l'état du tilt
    /// Debug
    std::vector<cv::Point2f> corners, predicted;
    Contours quad;
    cv::Point seed;
    double reprojErr = 0.0;
    double procMs = 0.0;   ///< temps de traitement de l'image par la vision (ms)
  };

  /// Image -> pose + inclinaison. Aucun thread ici : testable sur une vidéo.
  class SheetTracker {
    public:
      explicit SheetTracker(VisionProcessor& vision);
      TrackResult process(const cv::Mat& frame, double t);

      TiltDetector& tilt() { return tilt_; }
      /// Nouveau neutre, et numérotation des coins ré-alignée sur l'écran.
      void recalibrate();

    private:
      VisionProcessor& vision_;
      PoseSmoother smoother_;
      TiltDetector tilt_;
      std::vector<PointPredictor> predictors_;
      SheetFrame sheet_;
      bool sheetKnown_ = false;
      int sheetDoubt_ = 0;
      cv::Point seed_;
      double lastFound_ = -1.0;
  };

}

#endif // TRACKER_HPP
