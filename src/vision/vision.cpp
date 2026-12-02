#include "vision/vision.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <opencv2/imgproc.hpp>

#include "vision/utils.hpp"

namespace reva {

  namespace {

    // "3" ou "/dev/video3" -> 3 ; -1 si la source est un fichier.
    int cameraIndex(const std::string& source) {
      const std::string prefix = "/dev/video";
      const std::string num =
          source.compare(0, prefix.size(), prefix) == 0 ? source.substr(prefix.size()) : source;
      if (num.empty() || num.size() > 3) return -1;
      for (char c : num)
        if (c < '0' || c > '9') return -1;
      return std::atoi(num.c_str());
    }

  }

  VisionProcessor::VisionProcessor(const std::string& source, const std::string& camPath,
                                   bool mirrored) : mirrored_(mirrored) {
    const int index = cameraIndex(source);
    this->live_ = index >= 0;
    if (this->live_) {
      this->cap.open(index);
      // Une seule image en tampon : on veut la plus récente, pas une file de retard.
      this->cap.set(cv::CAP_PROP_BUFFERSIZE, 1);
    } else {
      this->cap.open(source);
    }
    if (!this->cap.isOpened()) {
      std::cerr << "Impossible d'ouvrir la source video : " << source << std::endl;
      exit(1);
    }
    loadCameraCalibration(camPath);
  }

  cv::Mat VisionProcessor::prepare(const cv::Mat& raw) const {
    cv::Mat out = raw;
    const int side = std::max(raw.cols, raw.rows);
    if (side > maxWorkingSide) {
      const double s = (double)maxWorkingSide / side;
      cv::resize(raw, out, cv::Size(), s, s, cv::INTER_AREA);
    }
    // Vue miroir : comme un vrai miroir, le côté droit du joueur apparaît à droite
    // de l'écran. Corrige aussi la correspondance gauche/droite du tilt.
    if (this->mirrored_) {
      cv::Mat flipped;
      cv::flip(out, flipped, 1);
      out = flipped;
    }
    return out;
  }

  void VisionProcessor::loadCameraCalibration(const std::string& camPath){
    this->fps = this->cap.get(cv::CAP_PROP_FPS);

    cv::Mat frame;
    if (!this->cap.read(frame) || frame.empty()) {
      std::cerr << "La source video ne fournit aucune image." << std::endl;
      exit(1);
    }
    // Taille des images APRÈS réduction : c'est elle que K doit décrire.
    this->frameSize = prepare(frame).size();
    if (!loadCameraParams(camPath, this->cam, this->frameSize, this->mirrored_)){
      std::cerr << "Impossible de charger les parametres de la camera :" << camPath << std::endl;
      exit(1);
    }
    std::cout << "Source " << frame.size() << " -> travail " << this->frameSize
              << " @ " << this->fps << " fps\nK =\n" << this->cam.K
              << "\ndist = " << this->cam.dist << std::endl;
  }

  cv::Mat VisionProcessor::getFrame(){
    cv::Mat frame;
    if (!this->cap.read(frame)) {
      if (this->live_) return cv::Mat();
      // Fin de la vidéo : on revient au début et on retente une lecture.
      this->cap.set(cv::CAP_PROP_POS_FRAMES, 0);
      if (!this->cap.read(frame)) return cv::Mat();
    }
    return prepare(frame);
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

}
