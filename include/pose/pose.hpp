#ifndef POSE_HPP
#define POSE_HPP

#define LARGECONST 1000
#define REDUCTIONFACTOR 0.25
#define GROWTHFACTOR 2

#include <opencv2/core.hpp>
#include <string>
#include <vector>

struct CameraParams {
  cv::Mat K;     // matrice intrinsèque 3x3
  cv::Mat dist;  // distorsion (k1, k2, p1, p2, k3)
};

// Charge K et dist depuis le YAML de calibration. Si frameSize est donné,
// K est mis à l'échelle de la résolution de la vidéo. Si mirrored, adapte ensuite
// les intrinsèques à une vue miroir (cx et p2 changent de signe/repère).
bool loadCameraParams(const std::string& path, CameraParams& cam,
                      cv::Size frameSize = cv::Size(), bool mirrored = true);

// Ordonne les 4 coins en repère écran : 0=TL, 1=TR, 2=BR, 3=BL de l'image.
std::vector<cv::Point2f> orderCorners(const std::vector<cv::Point>& quad);

// Coins de la feuille en mm, repère aligné écran : X vers la droite de l'image,
// Y vers le haut de l'image, Z vers la caméra. w/h = extension image de la feuille
// (paysage 297x210, portrait 210x297).
std::vector<cv::Point3f> a4ObjectPoints(float w = 297.f, float h = 210.f);

// Dimensions courantes de la feuille en mm (orientation écran).
struct SheetFrame {
  float w = 297.f;
  float h = 210.f;
};

// Pose de la feuille par rapport à la caméra. reprojErr : erreur moyenne en px.
// prevRvec/prevTvec (optionnels) : pose (lissée) de la frame précédente, pour lever
// l'ambiguïté plane d'IPPE en gardant la solution la plus proche. Nullptr au premier
// frame, après une nouvelle feuille ou après une perte de détection.
// sheetFrame (optionnel) : dimensions (portrait/paysage) déduites de l'image.
bool estimatePose(const std::vector<cv::Point2f>& imgPts, const CameraParams& cam,
                  cv::Mat& rvec, cv::Mat& tvec, double* reprojErr = nullptr,
                  const cv::Mat* prevRvec = nullptr, const cv::Mat* prevTvec = nullptr,
                  SheetFrame* sheetFrame = nullptr);

// Dessine un cube posé sur la feuille (debug 2D via projectPoints).
void drawCube(cv::Mat& img, const CameraParams& cam, const cv::Mat& rvec,
              const cv::Mat& tvec, float side = 100.f);

#endif // POSE_HPP
