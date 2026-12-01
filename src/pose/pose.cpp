#include "pose/pose.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numeric>
#include <opencv2/imgproc.hpp>
#if CV_VERSION_MAJOR >= 5
#include <opencv2/3d.hpp>
#else
#include <opencv2/calib3d.hpp>
#endif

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

  // Le miroir doit rester APRÈS une éventuelle mise à l'échelle de K sur frameSize.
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
                  SheetFrame* sheetFrame) {
  if (imgPts.size() != 4) return false;

  // Ordre attendu : TL, TR, BR, BL image. L'orientation suit l'ÉCRAN : si l'arête
  // "horizontale" (TL->TR) est plus longue que la "verticale" (TR->BR), on est en
  // paysage. Près de 45° la bascule peut osciller ; elle suit l'écran, pas la feuille.
  const double topEdge = cv::norm(imgPts[1] - imgPts[0]);
  const double sideEdge = cv::norm(imgPts[2] - imgPts[1]);
  float w = 297.f, h = 210.f;
  if (topEdge < sideEdge) {
    w = 210.f;
    h = 297.f;
  }
  std::vector<cv::Point3f> objPts = a4ObjectPoints(w, h);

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

  // Choix de la solution :
  // - si une pose précédente est fournie, on privilégie la CONTINUITÉ ;
  // - sinon on prend la plus faible erreur de reprojection.
  // Métrique de continuité : ||delta rvec|| + ||delta tvec|| / 300 mm.
  // La norme du delta de Rodrigues n'est pas une distance de rotation exacte, mais
  // c'est une borne suffisante pour comparer deux poses proches (documenté).
  const bool usePrev = prevRvec && prevTvec &&
                       !prevRvec->empty() && !prevTvec->empty();

  int best = -1;
  double bestScore = std::numeric_limits<double>::max();
  for (int i = 0; i < n; ++i) {
    if (tvecs[i].at<double>(2) <= 0) continue;  // feuille devant la caméra

    double score = errs[i];
    if (usePrev) {
      const double drot = cv::norm(rvecs[i] - *prevRvec);
      const double dtrans = cv::norm(tvecs[i] - *prevTvec);
      score = drot + dtrans / 300.0;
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
  if (sheetFrame) *sheetFrame = SheetFrame{w, h};
  return true;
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
