#ifndef VISION_HPP
#define VISION_HPP

#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>
#include <string>
#include <vector>

#include "pose/pose.hpp"

namespace reva {

  using Contours = std::vector<cv::Point>;

  class VisionProcessor {

    private:
      cv::VideoCapture cap;
      CameraParams cam;
      cv::Size frameSize;
      double fps = 0.0;
      bool live_ = true;
      bool mirrored_;   // vue miroir : flip vidéo + intrinsèques adaptées

      cv::Mat prepare(const cv::Mat& raw) const;  // réduction + miroir

    public:
      // Plus grand côté des images de travail, en pixels.
      static constexpr int maxWorkingSide = 640;

      // source : numéro de caméra ("0"), périphérique ("/dev/video9") ou fichier vidéo.
      VisionProcessor(const std::string& source, const std::string& camPath,
                      bool mirrored = true);

      void loadCameraCalibration(const std::string& camPath);
      cv::Mat getFrame();
      cv::Mat getPaperMask(const cv::Mat& frame, cv::Point seed, int saturation, int step);
      std::vector<Contours> getPaperContours(cv::Mat paperMask);
      Contours getPaperQuad(std::vector<Contours> contours);

      const CameraParams& getCameraParams() const;
      cv::Size getFrameSize() const;
      double getFps() const { return fps; }
      bool isLive() const { return live_; }

  };

}

#endif // VISION_HPP
