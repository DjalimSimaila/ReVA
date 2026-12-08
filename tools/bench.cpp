/**
 * @file bench.cpp
 * @brief reva_bench : validation du suivi sur données réelles, sans fenêtre OpenGL.
 *
 * Fait tourner la chaîne de vision complète (VisionProcessor -> SheetTracker : croissance
 * de région, contour, coins, Kalman, cornerSubPix, solvePnP IPPE, lissage) sur une image
 * fixe, une vidéo ou une caméra, puis affiche un bilan chiffré :
 *  - taux de détection de la feuille et nombre de pertes de suivi ;
 *  - erreur de reprojection moyenne / médiane / maximale (px), et part des images où la
 *    pose est fiable (reprojection < RELIABLE_PX) : une détection avec un mauvais coin
 *    compte comme « détectée » mais pas comme fiable ;
 *  - temps de traitement moyen et 95e centile (ms), cadence équivalente (images/s) ;
 *  - stabilité de la pose (écart-type de la position en mm, de l'orientation en degrés),
 *    significative sur une image fixe ou une scène immobile.
 *
 * En option, écrit le résultat annoté (cube 3D, axes, quadrilatère, coins avec le code
 * couleur de reva::config::CORNER_RGB) dans une image ou une vidéo, et/ou l'affiche.
 *
 * Usage :
 * @code
 * reva_bench <source> <camera.yaml> [--sortie f.png|f.avi|f.mp4] [--images N]
 *            [--afficher] [--miroir]
 * @endcode
 * Code de sortie : 0 si la feuille est détectée sur au moins 50 % des images.
 */
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/highgui.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include "cv_compat.hpp"

#include "config.hpp"
#include "errors.hpp"
#include "pose/tracker.hpp"
#include "vision/vision.hpp"

namespace {

  /// Seuil de reprojection (px) en dessous duquel une pose est jugée fiable.
  constexpr double RELIABLE_PX = 5.0;

  struct Stats {
    long frames = 0, found = 0, losses = 0, longestGap = 0;
    std::vector<double> procMs, reproj;
    std::vector<cv::Vec3d> positions;   // tvec (mm)
    std::vector<cv::Mat> rotations;     // R
  };

  double mean(const std::vector<double>& v) {
    double s = 0.0;
    for (double x : v) s += x;
    return v.empty() ? 0.0 : s / v.size();
  }

  double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, (size_t)(p * (v.size() - 1) + 0.5))];
  }

  // Image annotée : quadrilatère détecté, coins numérotés (code couleur commun), cube et
  // axes projetés, et bandeau de mesures.
  cv::Mat annotate(const reva::TrackResult& r, const CameraParams& cam, double ms) {
    cv::Mat img = r.frame.clone();
    if (!r.quad.empty())
      cv::polylines(img, std::vector<reva::Contours>{r.quad}, true, {0, 255, 255}, 1, cv::LINE_AA);
    if (r.found) drawCube(img, cam, r.rvec, r.tvec, reva::config::AR_CUBE_SIDE_MM);
    for (size_t i = 0; i < r.corners.size(); ++i) {
      const float* c = reva::config::CORNER_RGB[i % 4];
      const cv::Scalar color(255 * c[2], 255 * c[1], 255 * c[0]);
      cv::circle(img, r.corners[i], 7, color, 2, cv::LINE_AA);
      cv::putText(img, std::to_string(i), r.corners[i] + cv::Point2f(9, -9),
                  cv::FONT_HERSHEY_SIMPLEX, 0.55, color, 2, cv::LINE_AA);
    }
    const std::string text = r.found
        ? cv::format("feuille %.0f mm  reproj %.2f px  %.1f ms", cv::norm(r.tvec), r.reprojErr, ms)
        : cv::format("feuille non detectee  %.1f ms", ms);
    cv::rectangle(img, {0, 0}, {img.cols, 26}, {0, 0, 0}, cv::FILLED);
    cv::putText(img, text, {8, 18}, cv::FONT_HERSHEY_SIMPLEX, 0.5,
                r.found ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255), 1, cv::LINE_AA);
    return img;
  }

  bool isVideoPath(const std::string& p) {
    const size_t dot = p.find_last_of('.');
    if (dot == std::string::npos) return false;
    const std::string ext = p.substr(dot + 1);
    return ext == "avi" || ext == "mp4" || ext == "mkv" || ext == "mov";
  }

  int run(int argc, char** argv) {
    std::vector<std::string> pos;
    std::string outPath;
    long maxFrames = -1;
    bool show = false, mirrored = false;
    for (int i = 1; i < argc; ++i) {
      const std::string a = argv[i];
      if (a == "--sortie" && i + 1 < argc) outPath = argv[++i];
      else if (a == "--images" && i + 1 < argc) maxFrames = std::atol(argv[++i]);
      else if (a == "--afficher") show = true;
      else if (a == "--miroir") mirrored = true;
      else pos.push_back(a);
    }
    if (pos.size() < 2) {
      std::cerr << "Usage : reva_bench <source> <camera.yaml> [--sortie f.png|f.avi] "
                   "[--images N] [--afficher] [--miroir]\n";
      return 64;
    }

    reva::VisionProcessor vision(pos[0], pos[1], mirrored);
    const CameraParams& cam = vision.getCameraParams();
    reva::SheetTracker tracker(vision);

    // Nombre d'images : toute la vidéo, 90 passages sur une image fixe (les filtres
    // temporels convergent), 300 images en direct.
    const long count = vision.frameCount();
    if (maxFrames <= 0) maxFrames = vision.isStill() ? 90 : count > 0 ? count : 300;
    const double dt = 1.0 / (vision.getFps() > 1.0 ? vision.getFps() : reva::config::FILE_DEFAULT_FPS);

    cv::VideoWriter writer;
    const bool writeVideo = !outPath.empty() && isVideoPath(outPath);
    cv::Mat lastAnnotated;
    Stats st;
    long gap = 0;
    bool wasFound = false;

    for (long n = 0; n < maxFrames; ++n) {
      const cv::Mat frame = vision.getFrame();
      if (frame.empty()) break;
      const double t0 = (double)cv::getTickCount();
      // Horodatage synthétique à la cadence de la source : résultats reproductibles.
      const reva::TrackResult r = tracker.process(frame, n * dt);
      const double ms = ((double)cv::getTickCount() - t0) * 1000.0 / cv::getTickFrequency();

      ++st.frames;
      st.procMs.push_back(ms);
      if (r.found) {
        ++st.found;
        st.reproj.push_back(r.reprojErr);
        st.positions.emplace_back(r.tvec.at<double>(0), r.tvec.at<double>(1), r.tvec.at<double>(2));
        cv::Mat R;
        cv::Rodrigues(r.rvec, R);
        st.rotations.push_back(R);
        gap = 0;
      } else {
        if (wasFound) ++st.losses;
        st.longestGap = std::max(st.longestGap, ++gap);
      }
      wasFound = r.found;

      if (!outPath.empty() || show) {
        lastAnnotated = annotate(r, cam, ms);
        if (writeVideo) {
          if (!writer.isOpened()) {
            const bool mp4 = outPath.size() > 4 && outPath.substr(outPath.size() - 4) == ".mp4";
            writer.open(outPath, mp4 ? cv::VideoWriter::fourcc('m', 'p', '4', 'v')
                                     : cv::VideoWriter::fourcc('M', 'J', 'P', 'G'),
                        1.0 / dt, lastAnnotated.size());
            if (!writer.isOpened()) throw reva::Error("Impossible de creer " + outPath);
          }
          writer.write(lastAnnotated);
        }
        if (show) {
          cv::imshow("reva_bench", lastAnnotated);
          if ((cv::waitKey(1) & 0xFF) == 27) break;
        }
      }
    }
    if (!outPath.empty() && !writeVideo && !lastAnnotated.empty() &&
        !cv::imwrite(outPath, lastAnnotated))
      throw reva::Error("Impossible d'ecrire " + outPath);

    // Stabilité : écart-type de la position, et angle moyen à la rotation moyenne (approchée
    // par la première pose valide : suffisant pour une scène immobile).
    double posStd = 0.0, rotStdDeg = 0.0;
    if (st.positions.size() > 1) {
      cv::Vec3d m(0, 0, 0);
      for (const auto& p : st.positions) m += p;
      m *= 1.0 / st.positions.size();
      for (const auto& p : st.positions) posStd += cv::norm(p - m) * cv::norm(p - m);
      posStd = std::sqrt(posStd / st.positions.size());
      const cv::Mat& R0 = st.rotations[st.rotations.size() / 2];
      for (const cv::Mat& R : st.rotations) {
        const double c = (cv::trace(R0.t() * R)[0] - 1.0) * 0.5;
        const double a = std::acos(std::max(-1.0, std::min(1.0, c))) * 180.0 / CV_PI;
        rotStdDeg += a * a;
      }
      rotStdDeg = std::sqrt(rotStdDeg / st.rotations.size());
    }

    const double rate = st.frames ? 100.0 * st.found / st.frames : 0.0;
    const double meanMs = mean(st.procMs);
    std::printf("\n=== reva_bench : %s ===\n", pos[0].c_str());
    std::printf("Source            : %s, %dx%d (image de travail)\n",
                vision.isStill() ? "image fixe" : vision.isLive() ? "direct" : "video",
                vision.getFrameSize().width, vision.getFrameSize().height);
    std::printf("Images traitees   : %ld\n", st.frames);
    std::printf("Detection         : %ld/%ld (%.1f %%), %ld perte(s), plus longue %ld image(s)\n",
                st.found, st.frames, rate, st.losses, st.longestGap);
    const long reliable = std::count_if(st.reproj.begin(), st.reproj.end(),
                                        [](double e) { return e < RELIABLE_PX; });
    std::printf("Pose fiable       : %ld/%ld (%.1f %%), reprojection < %.0f px\n", reliable,
                st.frames, st.frames ? 100.0 * reliable / st.frames : 0.0, RELIABLE_PX);
    std::printf("Reprojection      : moyenne %.2f px, mediane %.2f px, max %.2f px\n",
                mean(st.reproj), percentile(st.reproj, 0.5),
                st.reproj.empty() ? 0.0 : *std::max_element(st.reproj.begin(), st.reproj.end()));
    std::printf("Traitement        : moyenne %.2f ms, 95e centile %.2f ms -> %.0f images/s\n",
                meanMs, percentile(st.procMs, 0.95), meanMs > 0 ? 1000.0 / meanMs : 0.0);
    if (!st.positions.empty()) {
      const cv::Vec3d& p = st.positions.back();
      std::printf("Derniere pose     : t = (%.0f, %.0f, %.0f) mm, distance %.0f mm\n",
                  p[0], p[1], p[2], cv::norm(p));
    }
    std::printf("Stabilite pose    : position %.2f mm, orientation %.2f deg (ecart-type)\n",
                posStd, rotStdDeg);
    if (!outPath.empty()) std::printf("Sortie annotee    : %s\n", outPath.c_str());
    return rate >= 50.0 ? 0 : 1;
  }

}  // namespace

int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const reva::Error& e) {
    std::cerr << "Erreur : " << e.what() << std::endl;
    return e.exitCode();
  } catch (const std::exception& e) {
    std::cerr << "Erreur inattendue : " << e.what() << std::endl;
    return 1;
  }
}
