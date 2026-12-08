/**
 * @file vision.hpp
 * @brief Acquisition (caméra, image, vidéo, flux) et détection du quadrilatère de la feuille.
 */
#ifndef VISION_HPP
#define VISION_HPP

#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>
#include <memory>
#include <string>
#include <vector>

#include "config.hpp"
#include "net/mjpeg_stream.hpp"
#include "pose/pose.hpp"

namespace reva {

  using Contours = std::vector<cv::Point>;

  class VisionProcessor {

    private:
      cv::VideoCapture cap;
      std::unique_ptr<MjpegStream> stream_;  ///< flux numéroté de l'app Quest
      long frameCounter_ = 0;
      CameraParams cam;
      cv::Size frameSize;
      double fps = 0.0;
      bool live_ = true;
      cv::Mat still_;   ///< source image fixe (jpg, png...) : renvoyée à chaque lecture
      bool mirrored_;   ///< vue miroir : flip vidéo + intrinsèques adaptées

      cv::Mat prepare(const cv::Mat& raw) const;  ///< réduction + miroir

    public:
      /// Plus grand côté des images de travail, en pixels.
      static constexpr int maxWorkingSide = config::MAX_WORKING_SIDE;

      /// source : numéro de caméra ("0"), périphérique ("/dev/video9"), image fixe
      /// (.jpg, .png, .bmp...), fichier vidéo ou URL (http://<ip-quest>:8080/, DroidCam,
      /// rtsp://...). Lève SourceError si la source ne s'ouvre pas, CalibrationError si
      /// camPath est illisible.
      VisionProcessor(const std::string& source, const std::string& camPath,
                      bool mirrored = true);

      void loadCameraCalibration(const std::string& camPath);
      /// frameId : numéro d'image du flux Quest (X-Frame-Id), sinon compteur local.
      cv::Mat getFrame(long* frameId = nullptr);
      cv::Mat getPaperMask(const cv::Mat& frame, cv::Point seed, int saturation, int step);
      std::vector<Contours> getPaperContours(cv::Mat paperMask);
      Contours getPaperQuad(std::vector<Contours> contours);

      const CameraParams& getCameraParams() const;
      cv::Size getFrameSize() const;
      double getFps() const { return fps; }
      bool isLive() const { return live_; }
      bool isMirrored() const { return mirrored_; }
      /// Vrai si la source est une image fixe (rejouée en boucle à FILE_DEFAULT_FPS).
      bool isStill() const { return !still_.empty(); }
      /// Nombre d'images d'un fichier vidéo (1 pour une image fixe, 0 si inconnu ou direct).
      long frameCount() const;

      /// Vrai si source désigne une caméra locale ("0", "/dev/video3").
      static bool isCameraSource(const std::string& source);
      /// Vrai si source est un fichier image (d'après l'extension).
      static bool isImageSource(const std::string& source);

  };

}

#endif // VISION_HPP
