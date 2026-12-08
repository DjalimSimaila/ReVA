#include "vision/vision.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include "cv_compat.hpp"  // OpenCV 5 : contourArea, convexHull... sont dans geometry

#include "errors.hpp"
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

  bool VisionProcessor::isCameraSource(const std::string& source) {
    return cameraIndex(source) >= 0;
  }

  bool VisionProcessor::isImageSource(const std::string& source) {
    const size_t dot = source.find_last_of('.');
    if (dot == std::string::npos || source.find("://") != std::string::npos) return false;
    std::string ext = source.substr(dot + 1);
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    static const char* exts[] = {"jpg", "jpeg", "png", "bmp", "tif", "tiff", "webp", "ppm", "pgm"};
    for (const char* e : exts)
      if (ext == e) return true;
    return false;
  }

  VisionProcessor::VisionProcessor(const std::string& source, const std::string& camPath,
                                   bool mirrored) : mirrored_(mirrored) {
    if (isImageSource(source)) {
      // Image fixe : lue une fois, puis renvoyée à chaque getFrame() comme une vidéo
      // immobile (le suivi, les filtres et le rendu fonctionnent sans changement).
      this->still_ = cv::imread(source, cv::IMREAD_COLOR);
      if (this->still_.empty()) throw SourceError("Impossible de lire l'image : " + source);
      this->live_ = false;
      loadCameraCalibration(camPath);
      return;
    }
    const int index = cameraIndex(source);
    const bool http = source.rfind("http://", 0) == 0;
    const bool url = http || source.find("://") != std::string::npos;
    this->live_ = index >= 0 || url;
    if (http) {
      // D'abord notre lecteur MJPEG (numéros d'image de l'app Quest), sinon FFmpeg
      // (DroidCam, caméras IP...).
      this->stream_ = std::make_unique<MjpegStream>();
      if (!this->stream_->open(source)) this->stream_.reset();
    }
    if (!this->stream_) {
      if (index >= 0) {
        this->cap.open(index);
        // Une seule image en tampon : on veut la plus récente, pas une file de retard.
        this->cap.set(cv::CAP_PROP_BUFFERSIZE, 1);
      } else if (url) {
        this->cap.open(source, cv::CAP_FFMPEG);
      } else {
        this->cap.open(source);
      }
      if (!this->cap.isOpened())
        throw SourceError("Impossible d'ouvrir la source video : " + source);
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
    cv::Mat frame;
    long id;
    bool ok;
    if (!this->still_.empty()) {
      this->fps = config::FILE_DEFAULT_FPS;
      frame = this->still_;
      ok = true;
    } else {
      this->fps = this->stream_ ? 0.0 : this->cap.get(cv::CAP_PROP_FPS);
      ok = this->stream_ ? this->stream_->read(frame, id) : this->cap.read(frame);
    }
    if (!ok || frame.empty()) throw SourceError("La source video ne fournit aucune image.");
    // Taille des images APRÈS réduction : c'est elle que K doit décrire.
    this->frameSize = prepare(frame).size();
    if (!loadCameraParams(camPath, this->cam, this->frameSize, this->mirrored_))
      throw CalibrationError("Impossible de charger les parametres de la camera : " + camPath);
    std::cout << "Source " << frame.size() << " -> travail " << this->frameSize
              << " @ " << this->fps << " fps\nK =\n" << this->cam.K
              << "\ndist = " << this->cam.dist << std::endl;
  }

  cv::Mat VisionProcessor::getFrame(long* frameId){
    cv::Mat frame;
    if (!this->still_.empty()) {
      if (frameId) *frameId = this->frameCounter_;
      this->frameCounter_++;
      return prepare(this->still_).clone();  // copie : l'appelant peut la modifier
    }
    if (this->stream_) {
      long id = -1;
      if (!this->stream_->read(frame, id) || frame.empty()) return cv::Mat();
      if (frameId) *frameId = id >= 0 ? id : this->frameCounter_;
      this->frameCounter_++;
      return prepare(frame);
    }
    if (!this->cap.read(frame)) {
      if (this->live_) return cv::Mat();
      // Fin de la vidéo : on revient au début et on retente une lecture.
      this->cap.set(cv::CAP_PROP_POS_FRAMES, 0);
      if (!this->cap.read(frame)) return cv::Mat();
    }
    if (frameId) *frameId = this->frameCounter_;
    this->frameCounter_++;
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

  long VisionProcessor::frameCount() const {
    if (!this->still_.empty()) return 1;
    if (this->live_ || this->stream_) return 0;
    const double n = this->cap.get(cv::CAP_PROP_FRAME_COUNT);
    return n > 0 ? (long)n : 0;
  }

  const CameraParams& VisionProcessor::getCameraParams() const {
    return this->cam;
  }

  cv::Size VisionProcessor::getFrameSize() const {
    return this->frameSize;
  }

}
