#include "vision/vision.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <opencv2/imgproc.hpp>

#include "vision/utils.hpp"

namespace reva {

  VisionProcessor::VisionProcessor(std::string videopath, std::string camPath,
                                   bool mirrored){
    this->mirrored_ = mirrored;
    this->cap = cv::VideoCapture(videopath);
    if (!this->cap.isOpened()) {
      std::cerr << "Le fichier :" << videopath << " n'est pas lisible ou n'existe pas." << std::endl;
      exit(1);
    }
    loadCameraCalibration(camPath);
  }

  VisionProcessor::VisionProcessor(int webcamid, std::string camPath, bool mirrored){
    this->mirrored_ = mirrored;
    this->cap = cv::VideoCapture(webcamid);
    if (!this->cap.isOpened()) {
      std::cerr << "Impossible de recuperer le flux de la webcam :" << webcamid << std::endl;
      exit(1);
    }
    loadCameraCalibration(camPath);
  }

  void VisionProcessor::loadCameraCalibration(const std::string& camPath){
    this->fps = this->cap.get(cv::CAP_PROP_FPS);
    this->delay = this->fps > 0 ? (int)(1000.0 / this->fps) : 30;

    cv::Mat frame;
    this->cap.read(frame);
    if (frame.rows > LARGECONST || frame.cols > LARGECONST)
      cv::resize(frame, frame, cv::Size(), REDUCTIONFACTOR, REDUCTIONFACTOR);

    // Taille des images APRÈS réduction : c'est elle que K doit décrire.
    this->frameSize = frame.size();
    if (!loadCameraParams(camPath, this->cam, this->frameSize, this->mirrored_)){
      std::cerr << "Impossible de charger les parametres de la camera :" << camPath << std::endl;
      exit(1);
    }
    std::cout << "K =\n" << this->cam.K << "\ndist = " << this->cam.dist << std::endl;
    std::cout << "Video Params : \n "
      << "width : " << frame.cols << "\n "
      << "hight : " << frame.rows << "\n "
      << std::endl;
  }

  cv::Mat VisionProcessor::getFrame(){
    cv::Mat frame;
    if (!this->cap.read(frame)) {
      // Fin de la vidéo : on revient au début et on retente une lecture.
      this->cap.set(cv::CAP_PROP_POS_FRAMES, 0);
      if (!this->cap.read(frame)) return cv::Mat();
    }
    if (frame.rows > LARGECONST || frame.cols > LARGECONST)
      cv::resize(frame, frame, cv::Size(), REDUCTIONFACTOR, REDUCTIONFACTOR);
    // Vue miroir : comme un vrai miroir, le côté droit du joueur apparaît à droite
    // de l'écran. Corrige aussi la correspondance gauche/droite du tilt.
    if (this->mirrored_)
      cv::flip(frame, frame, 1);
    return frame;
  }

  cv::Mat VisionProcessor::getPaperMask(const cv::Mat& frame, cv::Point seed, int saturation, int step){
    return growRegion(frame, seed, saturation, step);
  }

  std::vector<Contours> VisionProcessor::getPaperContours(cv::Mat paperMask){
    std::vector<Contours> contours;
    cv::findContours(paperMask, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    return contours;
  }

  Contours VisionProcessor::getPaperQuad(std::vector<Contours> contours){
    if (contours.empty()) return Contours();

    auto biggest = *std::max_element(contours.begin(), contours.end(),
        [](auto& a, auto& b){ return cv::contourArea(a) < cv::contourArea(b); });
    std::vector<cv::Point> hull, quad;
    cv::convexHull(biggest, hull);
    double peri = cv::arcLength(hull, true);
    for (double eps = 0.02; eps <= 0.06 && quad.size() != 4; eps += 0.01)
      cv::approxPolyDP(hull, quad, eps * peri, true);
    return quad;
  }

  const CameraParams& VisionProcessor::getCameraParams() const {
    return this->cam;
  }

  cv::Size VisionProcessor::getFrameSize() const {
    return this->frameSize;
  }

  int VisionProcessor::getDelay() const {
    return this->delay;
  }

}
