/**
 * @file pose.hpp
 * @brief Calibration caméra, ordre des coins et estimation de pose (solvePnP IPPE).
 */
#ifndef POSE_HPP
#define POSE_HPP

#include <opencv2/core.hpp>
#include <string>
#include <vector>

#include "config.hpp"

struct CameraParams {
  cv::Mat K;     ///< matrice intrinsèque 3x3
  cv::Mat dist;  ///< distorsion (k1, k2, p1, p2, k3)
};

/// Charge K et dist depuis le YAML de calibration. Si frameSize est donné,
/// K est mis à l'échelle de la résolution de la vidéo, grâce aux champs image_width /
/// image_height du YAML (résolution de calibration). Si mirrored, adapte ensuite
/// les intrinsèques à une vue miroir (cx et p2 changent de signe/repère).
bool loadCameraParams(const std::string& path, CameraParams& cam,
                      cv::Size frameSize = cv::Size(), bool mirrored = true);

/// Ordonne les 4 coins en repère écran : 0=TL, 1=TR, 2=BR, 3=BL de l'image.
std::vector<cv::Point2f> orderCorners(const std::vector<cv::Point>& quad);

/// Coins de la feuille en mm, repère aligné écran : X vers la droite de l'image,
/// Y vers le haut de l'image, Z vers la caméra. w/h = extension image de la feuille
/// (paysage 297x210, portrait 210x297).
std::vector<cv::Point3f> a4ObjectPoints(float w = reva::config::A4_LONG_MM,
                                        float h = reva::config::A4_SHORT_MM);

/// Dimensions courantes de la feuille en mm (orientation écran).
struct SheetFrame {
  float w = reva::config::A4_LONG_MM;
  float h = reva::config::A4_SHORT_MM;
};

/// Pose de la feuille par rapport à la caméra. reprojErr : erreur moyenne en px.
/// prevRvec/prevTvec (optionnels) : pose (lissée) de la frame précédente, pour lever
/// l'ambiguïté plane d'IPPE quand les reprojections sont indiscernables. Nullptr au premier
/// frame, après une nouvelle feuille ou après une perte de détection.
/// sheet : dimensions de la feuille dans l'ordre des coins (voir chooseSheetFrame).
bool estimatePose(const std::vector<cv::Point2f>& imgPts, const CameraParams& cam,
                  cv::Mat& rvec, cv::Mat& tvec, double* reprojErr = nullptr,
                  const cv::Mat* prevRvec = nullptr, const cv::Mat* prevTvec = nullptr,
                  const SheetFrame& sheet = SheetFrame());

/// Portrait ou paysage : l'hypothèse de plus faible erreur de reprojection. Comparer les
/// longueurs d'arêtes image ne suffit pas, la perspective les déforme.
SheetFrame chooseSheetFrame(const std::vector<cv::Point2f>& imgPts, const CameraParams& cam,
                            double* err = nullptr, double* otherErr = nullptr);

/// Dessine un cube posé sur la feuille (debug 2D via projectPoints).
void drawCube(cv::Mat& img, const CameraParams& cam, const cv::Mat& rvec,
              const cv::Mat& tvec, float side = reva::config::AR_CUBE_SIDE_MM);

#endif // POSE_HPP
