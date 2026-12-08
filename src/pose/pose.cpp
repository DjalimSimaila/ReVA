#include "pose/pose.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numeric>
#include <opencv2/imgproc.hpp>
#include "cv_compat.hpp"  // calib3d (OpenCV 4) ou 3d/geometry (OpenCV 5)

namespace {

  // Passe K (calibrée en calib) à la résolution de travail frame.
  // Les fx/fy/cx/cy sont en pixels : ils n'ont de sens qu'à une résolution donnée.
  void scaleIntrinsics(CameraParams& cam, cv::Size calib, cv::Size frame) {
    cv::Mat& K = cam.K;

    // Vidéo portrait alors que la calibration est en paysage (ou l'inverse) : image
    // tournée de 90°. Le sens est inconnu : on suppose horaire (cx' = H - cy), et on
    // annule la distorsion tangentielle, qui dépendrait de ce sens.
    if ((calib.width > calib.height) != (frame.width > frame.height)) {
      std::cerr << "Calibration " << calib << " vs image " << frame
                << " : orientation differente, K tournee de 90 deg (approx.)." << std::endl;
      std::swap(K.at<double>(0, 0), K.at<double>(1, 1));
      const double cx = K.at<double>(0, 2), cy = K.at<double>(1, 2);
      K.at<double>(0, 2) = calib.height - cy;
      K.at<double>(1, 2) = cx;
      if (cam.dist.total() >= 4) cam.dist.at<double>(0, 2) = cam.dist.at<double>(0, 3) = 0.0;
      calib = cv::Size(calib.height, calib.width);
    }

    const double sx = (double)frame.width / calib.width;
    const double sy = (double)frame.height / calib.height;

    if (std::fabs(sx / sy - 1.0) < 0.02) {
      // Même ratio : simple mise à l'échelle.
      K.at<double>(0, 0) *= sx;
      K.at<double>(0, 2) *= sx;
      K.at<double>(1, 1) *= sy;
      K.at<double>(1, 2) *= sy;
      return;
    }

    // Ratio différent (16:9 -> 4:3...) : on suppose un recadrage centré, sans étirement.
    std::cerr << "Calibration " << calib << " vs image " << frame
              << " : ratio different, recadrage centre suppose. Recalibrez cette camera"
                 " a sa resolution d'utilisation." << std::endl;
    const double s = std::max(sx, sy);
    K.at<double>(0, 0) *= s;
    K.at<double>(1, 1) *= s;
    K.at<double>(0, 2) = (K.at<double>(0, 2) - calib.width * 0.5) * s + frame.width * 0.5;
    K.at<double>(1, 2) = (K.at<double>(1, 2) - calib.height * 0.5) * s + frame.height * 0.5;
  }

  // Angle (rad) entre deux rotations. Ne PAS comparer les rvec directement : feuille
  // face caméra, la rotation vaut ~180 deg et rvec saute de +pi à -pi.
  double rotationAngle(const cv::Mat& rvecA, const cv::Mat& rvecB) {
    cv::Mat Ra, Rb;
    cv::Rodrigues(rvecA, Ra);
    cv::Rodrigues(rvecB, Rb);
    const double c = (Ra.dot(Rb) - 1.0) * 0.5;  // trace(Ra^T Rb) = <Ra, Rb>
    return std::acos(std::max(-1.0, std::min(1.0, c)));
  }

  // Deux solutions IPPE sont jugées ambiguës si leurs erreurs de reprojection sont
  // indiscernables au bruit près : err <= ratio * min + marge (px).
  constexpr double AMBIGUITY_RATIO = 1.5;
  constexpr double AMBIGUITY_MARGIN_PX = 0.3;

}

bool loadCameraParams(const std::string& path, CameraParams& cam, cv::Size frameSize,
                      bool mirrored) {
  cv::FileStorage fs(path, cv::FileStorage::READ);
  if (!fs.isOpened()) {
    std::cerr << "Impossible d'ouvrir " << path << std::endl;
    return false;
  }
  fs["camera_matrix"] >> cam.K;
  fs["distortion_coefficients"] >> cam.dist;
  if (cam.K.empty()) return false;
  if (cam.dist.empty()) cam.dist = cv::Mat::zeros(1, 5, CV_64F);
  cam.K.convertTo(cam.K, CV_64F);
  cam.dist.convertTo(cam.dist, CV_64F);
  cam.dist = cam.dist.reshape(1, 1);  // 1xN, pour indexer p1/p2 sans ambiguïté

  if (frameSize.area() > 0) {
    int calibW = 0, calibH = 0;
    fs["image_width"] >> calibW;
    fs["image_height"] >> calibH;
    if (calibW <= 0 || calibH <= 0) {
      // Résolution de calibration absente (cas du input_camera.yaml du sujet) : on la
      // déduit du point principal, supposé au centre de l'image calibrée. Sans cela, K
      // serait appliquée telle quelle à des images réduites (pose fausse d'un facteur 2).
      calibW = (int)std::lround(2.0 * cam.K.at<double>(0, 2));
      calibH = (int)std::lround(2.0 * cam.K.at<double>(1, 2));
      std::cerr << path << " : image_width/image_height absents, calibration supposee en "
                << calibW << "x" << calibH << " (2 cx x 2 cy)." << std::endl;
    }
    if (calibW > 0 && calibH > 0)
      scaleIntrinsics(cam, cv::Size(calibW, calibH), frameSize);
  }

  // Le miroir doit rester APRÈS la mise à l'échelle de K sur frameSize.
  // Vue miroir (flip horizontal des images) : les intrinsèques doivent suivre.
  //  * cx' = W - cx, avec W = largeur de travail (frameSize.width, post-resize).
  //    (À 1 px près selon la convention pixel-centre ; on suit la formule W - cx.)
  //  * distorsion [k1,k2,p1,p2,k3] : k1,k2,k3 inchangés (symétrie radiale) et
  //    p2' = -p2, p1 inchangé.
  //    Dérivation : x_d = x(1+kr²) + 2p1·xy + p2(r²+2x²). Pour x -> -x :
  //      x_d(-x) = -x(1+kr²) - 2p1·xy + p2(r²+2x²)
  //      -x_d(x) = -x(1+kr²) - 2p1·xy - p2(r²+2x²)
  //    D'où p1' = p1 et p2' = -p2 (mettre +p2 serait faux).
  if (mirrored) {
    const double W = frameSize.width > 0
        ? (double)frameSize.width
        : 2.0 * cam.K.at<double>(0, 2);  // repli : centre supposé au milieu
    cam.K.at<double>(0, 2) = W - cam.K.at<double>(0, 2);
    if (cam.dist.total() >= 4)
      cam.dist.at<double>(0, 3) = -cam.dist.at<double>(0, 3);
  }

  return true;
}

std::vector<cv::Point2f> orderCorners(const std::vector<cv::Point>& quad) {
  std::vector<cv::Point2f> pts(quad.begin(), quad.end());
  cv::Point2f c(0, 0);
  for (auto& p : pts) c += p;
  c *= 0.25f;

  // Tri par angle autour du centre -> sens horaire à l'écran (axe y vers le bas).
  std::sort(pts.begin(), pts.end(), [&](const cv::Point2f& a, const cv::Point2f& b) {
    return std::atan2(a.y - c.y, a.x - c.x) < std::atan2(b.y - c.y, b.x - c.x);
  });

  // On démarre sur le coin le plus en haut à gauche de l'IMAGE (x+y minimal).
  // Résultat : 0=TL, 1=TR, 2=BR, 3=BL (repère aligné écran). L'orientation
  // portrait/paysage est gérée par les dimensions objet, pas par cet ordre.
  int start = 0;
  for (int i = 1; i < 4; ++i)
    if (pts[i].x + pts[i].y < pts[start].x + pts[start].y) start = i;
  std::rotate(pts.begin(), pts.begin() + start, pts.end());
  return pts;
}

std::vector<cv::Point3f> a4ObjectPoints(float w, float h) {
  // Même ordre que orderCorners : TL, TR, BR, BL en repère écran.
  // Repère aligné écran : X vers la droite de l'image, Y vers le haut de l'image,
  // Z = X ^ Y sort de la feuille vers la caméra. w/h = extension image.
  return {
      {-w / 2,  h / 2, 0},
      { w / 2,  h / 2, 0},
      { w / 2, -h / 2, 0},
      {-w / 2, -h / 2, 0},
  };
}

bool estimatePose(const std::vector<cv::Point2f>& imgPts, const CameraParams& cam,
                  cv::Mat& rvec, cv::Mat& tvec, double* reprojErr,
                  const cv::Mat* prevRvec, const cv::Mat* prevTvec,
                  const SheetFrame& sheet) {
  if (imgPts.size() != 4) return false;

  std::vector<cv::Point3f> objPts = a4ObjectPoints(sheet.w, sheet.h);

  // IPPE générique : cible plane quelconque (notre A4 297x210 n'est pas un carré).
  // Il renvoie jusqu'à 2 solutions (ambiguïté plane classique, poses quasi-miroir).
  std::vector<cv::Mat> rvecs, tvecs;
  const int n = cv::solvePnPGeneric(objPts, imgPts, cam.K, cam.dist, rvecs, tvecs,
                                    false, cv::SOLVEPNP_IPPE);
  if (n <= 0) return false;

  // Erreur de reprojection de chaque solution (calcul manuel, robuste).
  std::vector<double> errs(n, 0.0);
  for (int i = 0; i < n; ++i) {
    std::vector<cv::Point2f> proj;
    cv::projectPoints(objPts, rvecs[i], tvecs[i], cam.K, cam.dist, proj);
    double e = 0.0;
    for (size_t j = 0; j < proj.size(); ++j) e += cv::norm(proj[j] - imgPts[j]);
    errs[i] = e / proj.size();
  }

  // Choix de la solution : la REPROJECTION d'abord. La continuité avec la pose
  // précédente ne départage que les solutions ambiguës (feuille quasi face caméra) ;
  // utilisée seule, elle reste verrouillée sur la solution miroir.
  double minErr = std::numeric_limits<double>::max();
  for (int i = 0; i < n; ++i)
    if (tvecs[i].at<double>(2) > 0) minErr = std::min(minErr, errs[i]);

  const bool usePrev = prevRvec && prevTvec &&
                       !prevRvec->empty() && !prevTvec->empty();

  int best = -1;
  double bestScore = std::numeric_limits<double>::max();
  for (int i = 0; i < n; ++i) {
    if (tvecs[i].at<double>(2) <= 0) continue;  // feuille devant la caméra

    double score = errs[i];
    if (usePrev) {
      if (errs[i] > AMBIGUITY_RATIO * minErr + AMBIGUITY_MARGIN_PX) continue;
      score = rotationAngle(rvecs[i], *prevRvec) +
              cv::norm(tvecs[i] - *prevTvec) / 300.0;
    }
    if (score < bestScore) {
      bestScore = score;
      best = i;
    }
  }
  if (best < 0) return false;

  rvec = rvecs[best].clone();
  tvec = tvecs[best].clone();
  if (reprojErr) *reprojErr = errs[best];
  return true;
}

SheetFrame chooseSheetFrame(const std::vector<cv::Point2f>& imgPts, const CameraParams& cam,
                            double* err, double* otherErr) {
  const SheetFrame frames[2] = {{297.f, 210.f}, {210.f, 297.f}};
  double errs[2];
  for (int i = 0; i < 2; ++i) {
    cv::Mat r, t;
    if (!estimatePose(imgPts, cam, r, t, &errs[i], nullptr, nullptr, frames[i]))
      errs[i] = std::numeric_limits<double>::max();
  }
  const int best = errs[0] <= errs[1] ? 0 : 1;
  if (err) *err = errs[best];
  if (otherErr) *otherErr = errs[1 - best];
  return frames[best];
}

void drawCube(cv::Mat& img, const CameraParams& cam, const cv::Mat& rvec,
              const cv::Mat& tvec, float s) {
  float h = s / 2;
  std::vector<cv::Point3f> cube = {
      {-h, -h, 0}, {h, -h, 0}, {h, h, 0}, {-h, h, 0},  // base sur la feuille
      {-h, -h, s}, {h, -h, s}, {h, h, s}, {-h, h, s},  // haut (Z vers la caméra)
  };
  std::vector<cv::Point2f> p;
  cv::projectPoints(cube, rvec, tvec, cam.K, cam.dist, p);

  const cv::Scalar base(0, 200, 0), top(255, 100, 0), pillar(0, 200, 255);
  for (int i = 0; i < 4; ++i) {
    cv::line(img, p[i], p[(i + 1) % 4], base, 2, cv::LINE_AA);
    cv::line(img, p[i + 4], p[(i + 1) % 4 + 4], top, 2, cv::LINE_AA);
    cv::line(img, p[i], p[i + 4], pillar, 2, cv::LINE_AA);
  }
  // Repère : X rouge, Y vert, Z bleu
  cv::drawFrameAxes(img, cam.K, cam.dist, rvec, tvec, s * 0.8f, 3);
}
