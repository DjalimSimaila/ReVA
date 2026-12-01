#include <chrono>
#include <iostream>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

#include "game/game.hpp"
#include "game/mapLoader.hpp"
#include "pose/prediction.hpp"
#include "pose/pose.hpp"
#include "pose/smoothing.hpp"
#include "pose/tilt.hpp"
#include "rendering/renderer.hpp"
#include "vision/utils.hpp"
#include "vision/vision.hpp"

// Usage : ./CoursOpenCv [video] [camera.yaml]
int main(int argc, char* argv[]) {
  std::string camPath = argc > 2 ? argv[2] : "../input_camera.yaml";

  reva::VisionProcessor vision(0, camPath);
  const CameraParams& cam = vision.getCameraParams();
  cv::Size frameSize = vision.getFrameSize();

  std::vector<PointPredictor> pf(4);
  std::vector<cv::Point2f> predictedPosition(4);
  reva::PoseSmoother poseSmoother;
  reva::TiltDetector tilt;
  SheetFrame sheetFrame;

  cv::namedWindow("A_good_name", cv::WINDOW_AUTOSIZE);
  if (!glCubeInit(cam, frameSize)) return 1;

  // Jeu de rythme : map d'exemple, puis chargement des textures (contexte GL actif).
  reva::Beatmap beatmap;
  if (!reva::loadMap("../assets/maps/demo.json", beatmap)) {
    std::cerr << "Impossible de charger ../assets/maps/demo.json" << std::endl;
    glCubeClose();
    return 1;
  }
  reva::RhythmGame game(beatmap.notes, beatmap.approach);

  if (!glRhythmInit()) {
    std::cerr << "Impossible de charger les textures du jeu (../assets)." << std::endl;
    glCubeClose();
    return 1;
  }

  // La partie démarre à la première détection de la feuille.
  bool started = false;
  std::chrono::steady_clock::time_point startTime;

  // Pause non bloquante : le temps du jeu est gelé via pausedDuration / pausedAtNow.
  bool paused = false;
  double pausedDuration = 0.0;
  double pausedAtNow = 0.0;
  std::chrono::steady_clock::time_point pauseStart;

  cv::Point seed(frameSize.width / 2, frameSize.height / 2);
  while (true) {
    auto nowTp = std::chrono::steady_clock::now();

    // Commandes de la fenêtre OpenGL (GLFW) : P = passthrough, Espace = pause,
    // T = plan de référence du tilt.
    if (glPollPassthroughToggle()) glCubeToggleBackground();
    if (glPollTiltPlaneToggle()) glCubeToggleTiltPlane();

    double now = 0.0;
    if (started) {
      now = std::chrono::duration<double>(nowTp - startTime).count() - pausedDuration;
      if (now < 0.0) now = 0.0;
    }

    if (glPollPauseToggle()) {
      if (!paused) {
        paused = true;
        pausedAtNow = now;
        pauseStart = nowTp;
      } else {
        pausedDuration += std::chrono::duration<double>(nowTp - pauseStart).count();
        paused = false;
        if (started) {
          now = std::chrono::duration<double>(nowTp - startTime).count() - pausedDuration;
          if (now < 0.0) now = 0.0;
        }
      }
    }
    if (paused) now = pausedAtNow;

    // Touche R (callback GLFW) : remet la partie à zéro.
    bool reset = glRhythmPollReset();
    if (reset) {
      game.reset();
      started = false;
      now = 0.0;
      pausedAtNow = 0.0;
      pausedDuration = 0.0;
      if (paused) pauseStart = nowTp;
      int drainDir;
      while (glRhythmPollTap(&drainDir)) {}
    }

    cv::Mat frame = vision.getFrame();
    if (frame.empty()) break;

    // Fond du rendu OpenGL : image caméra brute (avant annotations de debug).
    glCubeSetBackground(frame);

    bool found = false;  // feuille trouvée sur cette image ?
    cv::Mat rvec, tvec;  // sa pose (si trouvée)

    // Croissance de région + recherche du plus grand quadrilatère
    cv::Mat black = vision.getPaperMask(frame, seed, 15, 8);
    reva::Contours quad = vision.getPaperQuad(vision.getPaperContours(black));

    if (!quad.empty())
      cv::drawContours(frame, quad, -1, {0, 255, 255});

    if (quad.size() == 4) {
      // 1) Ordre géométrique, puis continuité temporelle avec la frame précédente.
      const bool hadPrevCorners = poseSmoother.hasPreviousCorners();
      std::vector<cv::Point2f> corners = orderCorners(quad);
      bool newSheet = false;
      corners = poseSmoother.orderContinuously(corners, &newSheet);

      // Nouvelle feuille : les filtres de Kalman repartent de zéro.
      if (newSheet)
        for (auto& p : pf) p.reset();

      seed = cv::Point((corners[0].x + corners[2].x) / 2,
                       (corners[0].y + corners[2].y) / 2);

      // Les coins sont déjà alignés physiquement : pf[i] suit corners[i] sans
      // réordonner le tableau (le faire appliquerait la permutation deux fois).
      for (int i = 0; i < 4; i++) {
        cv::Point2f predicted = pf[i].predict();
        predictedPosition[i] = (newSheet || !hadPrevCorners) ? corners[i] : predicted;
        cv::Mat measurement = (cv::Mat_<float>(2, 1) << corners[i].x, corners[i].y);
        pf[i].correct(measurement);
      }
      // 2) Raffinement sub-pixel sur l'image en niveaux de gris
      cv::Mat gray = toGrayScale(frame);
      cv::cornerSubPix(gray, corners, cv::Size(7, 7), cv::Size(-1, -1),
          cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::COUNT, 30, 0.01));
      poseSmoother.setPreviousCorners(corners);

      // 3) Pose brute de la feuille (l'erreur de reprojection reste celle du brut).
      // On passe la pose lissée de la frame PRÉCÉDENTE (getters) : estimatePose est
      // appelé avant smooth(), donc l'état retourné est bien celui d'avant cette frame.
      cv::Mat rvecRaw, tvecRaw;
      double err = 0;
      found = estimatePose(corners, cam, rvecRaw, tvecRaw, &err,
                           poseSmoother.previousRvec(),
                           poseSmoother.previousTvec(),
                           &sheetFrame);
      if (found) {
        // 4) Lissage APRÈS estimatePose : scène 3D et debug utilisent la pose lissée.
        poseSmoother.smooth(rvecRaw, tvecRaw, rvec, tvec);
        // Inclinaison calculée sur la rotation lissée (gelée si la feuille est perdue).
        tilt.update(rvec);
        drawCube(frame, cam, rvec, tvec, 100.f);
        cv::putText(frame,
            cv::format("dist=%.0f mm  reproj=%.2f px", cv::norm(tvec), err),
            {10, 30}, cv::FONT_HERSHEY_SIMPLEX, 0.8, {0, 255, 255}, 2);
      }
      for (int i = 0; i < 4; ++i) {
        cv::circle(frame, predictedPosition[i], 2, cv::Scalar(0, 255, 0), -1); // position prédite en vert
        cv::circle(frame, corners[i], 1, cv::Scalar(0, 0, 255), cv::FILLED);
        cv::putText(frame, std::to_string(i), corners[i] + cv::Point2f(8, -8),
            cv::FONT_HERSHEY_SIMPLEX, 0.7, {0, 0, 255}, 2);
      }
    }
    if (!found) poseSmoother.markLost();

    // Horloge du jeu : démarre à la première détection de la feuille.
    if (!started && found) {
      started = true;
      startTime = nowTp;
      now = 0.0;
      pausedDuration = 0.0;
      pausedAtNow = 0.0;
      if (paused) pauseStart = nowTp;
    }
    if (started && !reset && !paused) {
      // Un seul flux de taps : clavier debug + transitions d'inclinaison.
      int tapDir;
      while (glRhythmPollTap(&tapDir)) game.tap(tapDir, now);
      for (int d = 0; d < 4; ++d)
        if (tilt.tap(d)) game.tap(d, now);
      game.update(now);
    } else if (paused) {
      // En pause : on vide les taps en attente pour éviter une rafale au retour.
      int drainDir;
      while (glRhythmPollTap(&drainDir)) {}
      for (int d = 0; d < 4; ++d) tilt.tap(d);
    }
    glCubeSetGame(&game, &tilt, sheetFrame, now);

    cv::circle(frame, seed, 10, cv::Scalar(255, 255, 0), -1); // graine de la croissance de région

    // État du passthrough (touche 'p').
    cv::putText(frame, glCubeBackgroundEnabled() ? "passthrough : ON" : "passthrough : OFF",
        {10, 60}, cv::FONT_HERSHEY_SIMPLEX, 0.7,
        glCubeBackgroundEnabled() ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255), 2);

    // Inclinaison brute pour aider à régler TILT_SIGN_X / TILT_SIGN_Y.
    cv::putText(frame,
        cv::format("tilt right=%.1f up=%.1f | plan %s",
                   tilt.angleRight(), tilt.angleUp(),
                   glCubeTiltPlaneEnabled() ? "ON" : "OFF"),
        {10, 90}, cv::FONT_HERSHEY_SIMPLEX, 0.7, {255, 255, 0}, 2);

    if (paused)
      cv::putText(frame, "PAUSE", {10, 120}, cv::FONT_HERSHEY_SIMPLEX, 1.0,
          {0, 0, 255}, 2);

    imshow("mask", black);
    imshow("A_good_name", frame);
    if (!glCubeDraw(found, rvec, tvec)) break;

    // Pompe les événements highgui (les fenêtres imshow en ont besoin). Les touches
    // du jeu sont désormais gérées par GLFW, dans la fenêtre OpenGL.
    cv::waitKey(vision.getDelay());
  }
  glCubeClose();
  return 0;
}
