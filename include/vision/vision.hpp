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
      double fps;
      int delay;
      bool mirrored_;   // vue miroir : flip vidéo + intrinsèques adaptées

    public:
      VisionProcessor(std::string videopath = "../videos/prof.mp4",
                      std::string camPath = "../input_camera.yaml",
                      bool mirrored = true);
      VisionProcessor(int webcamid = 0,
                      std::string camPath = "../input_camera.yaml",
                      bool mirrored = true);

      void loadCameraCalibration(const std::string& camPath);
      cv::Mat getFrame();
      cv::Mat getPaperMask(const cv::Mat& frame, cv::Point seed, int saturation, int step);
      std::vector<Contours> getPaperContours(cv::Mat paperMask);
      Contours getPaperQuad(std::vector<Contours> contours);

      const CameraParams& getCameraParams() const;
      cv::Size getFrameSize() const;
      int getDelay() const;

  };

}

#endif // VISION_HPP
