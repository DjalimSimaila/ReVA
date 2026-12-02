#include <algorithm>
#include <cstdlib>
#include <array>
#include <fstream>
#include <iterator>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <opencv2/core.hpp>
#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

#include "audio/audio.hpp"
#include "game/game.hpp"
#include "game/mapLoader.hpp"
#include "game/session.hpp"
#include "net/headset.hpp"
#include "net/mjpeg_stream.hpp"
#include "pose/trackingThread.hpp"
#include "rendering/renderer.hpp"
#include "vision/vision.hpp"

namespace {

// Fenêtres de debug OpenCV (touche D).
void showDebug(const reva::TrackResult& r, const CameraParams& cam) {
  cv::Mat img = r.frame.clone();
  if (!r.quad.empty())
    cv::drawContours(img, std::vector<reva::Contours>{r.quad}, -1, {0, 255, 255});
  if (r.found) drawCube(img, cam, r.rvec, r.tvec, 100.f);
  for (size_t i = 0; i < r.corners.size(); ++i) {
    cv::circle(img, r.predicted[i], 2, {0, 255, 0}, -1);  // position prédite (Kalman)
    cv::circle(img, r.corners[i], 2, {0, 0, 255}, -1);
    cv::putText(img, std::to_string(i), r.corners[i] + cv::Point2f(8, -8),
        cv::FONT_HERSHEY_SIMPLEX, 0.6, {0, 0, 255}, 2);
  }
  cv::circle(img, r.seed, 6, {255, 255, 0}, -1);
  if (r.found)
    cv::putText(img, cv::format("dist=%.0f mm reproj=%.2f px", cv::norm(r.tvec), r.reprojErr),
        {10, 25}, cv::FONT_HERSHEY_SIMPLEX, 0.6, {0, 255, 255}, 2);
  cv::putText(img, cv::format("tilt right=%+.1f up=%+.1f", r.tilt.angleRight(), r.tilt.angleUp()),
      {10, 50}, cv::FONT_HERSHEY_SIMPLEX, 0.6, {255, 255, 0}, 2);
  cv::imshow("mask", r.mask);
  cv::imshow("debug", img);
}

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

const char* modeName(const reva::RhythmGame& g) {
  return g.mode() == reva::RhythmGame::Position ? "Position (H : mode tap)"
                                                : "Tap + retour (H : mode position)";
}

std::vector<std::string> hudFor(const reva::GameSession& s, const reva::RhythmGame& g,
                                const reva::TrackResult& r, double now) {
  using S = reva::GameSession;
  switch (s.phase()) {
    case S::WaitSheet: return {"Montre la feuille a la camera", modeName(g)};
    case S::Calibrate:
      return {"Tiens la feuille immobile",
              cv::format("%d %%", (int)(100 * r.tilt.calibrationProgress()) / 10 * 10),
              modeName(g)};
    case S::Paused: return {"PAUSE", "Espace : reprendre"};
    case S::Lost:   return {"Feuille perdue"};
    case S::Play:
      if (s.clock().countdown(now) > 0.0)
        return {std::to_string((int)(s.clock().countdown(now) * 2) + 1)};
      if (!r.tilt.calibrated()) return {"Tiens la feuille immobile"};
      return {};
    case S::Finished:
    case S::Failed:
      return {s.phase() == S::Failed ? "ECHEC" : "TERMINE",
              cv::format("Score %d   Precision %.1f %%", g.score(), g.accuracy()),
              cv::format("Combo max %d   Miss %d", g.maxCombo(), g.count(reva::Miss)),
              cv::format("Decalage moyen %+.0f ms", g.meanErrorMs()),
              "R : rejouer", modeName(g)};
  }
  return {};
}

}

// Usage : ./CoursOpenCv [source] [camera.yaml] [map.json] [latence_ms] [--casque ip[:port]]
//   source      : "0", /dev/videoN, fichier vidéo ou URL (caméra du Quest :
//                 http://127.0.0.1:8080/ avec adb forward, ou http://<ip-quest>:8080/)
//   camera.yaml : calibration, ou "auto" pour la demander à l'app Quest (<url>/calib.yaml)
//   --casque    : app Quest à qui envoyer la pose de la feuille (port 8081 par défaut).
//                 Le son passe alors dans le casque ; --son-pc le garde aussi sur le PC.
int main(int argc, char* argv[]) {
  std::vector<std::string> args;
  std::string headsetAddr;
  bool keepPcSound = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--casque" && i + 1 < argc) headsetAddr = argv[++i];
    else if (a == "--son-pc") keepPcSound = true;
    else args.push_back(a);
  }
  auto arg = [&](size_t i, const char* def) { return i < args.size() ? args[i] : std::string(def); };
  const std::string source = arg(0, "0");
  std::string camPath = arg(1, "../input_camera.yaml");
  const std::string mapPath = arg(2, "../assets/maps/digital-screen/map.json");
  // Retard caméra + filtre, soustrait à l'instant des taps d'inclinaison.
  double latency = std::atof(arg(3, "60").c_str()) / 1000.0;

  if (camPath == "auto") {
    // L'app Quest connaît les paramètres exacts de sa caméra : on les récupère.
    const bool http = source.rfind("http://", 0) == 0;
    const std::string base = http ? source.substr(0, source.find('/', 7)) : source;
    std::string yaml;
    if (!http || !reva::MjpegStream::httpGet(base + "/calib.yaml", yaml)) {
      std::cerr << "Calibration auto impossible : " << base << "/calib.yaml" << std::endl;
      return 1;
    }
    camPath = "../quest_camera.yaml";
    std::ofstream(camPath) << yaml;
    std::cout << "Calibration du casque enregistree dans " << camPath << std::endl;
  }

  std::unique_ptr<reva::HeadsetLink> headset;
  if (!headsetAddr.empty()) headset = std::make_unique<reva::HeadsetLink>(headsetAddr);

  reva::Beatmap beatmap;
  if (!reva::loadMap(mapPath, beatmap) || beatmap.notes.empty()) {
    std::cerr << "Impossible de charger " << mapPath << std::endl;
    return 1;
  }

  // Caméra du casque (vue à la première personne) : pas de miroir, et la pose envoyée
  // au casque doit être celle de la vraie caméra.
  const bool firstPerson = headset || arg(1, "") == "auto";
  reva::VisionProcessor vision(source, camPath, !firstPerson);
  const CameraParams& cam = vision.getCameraParams();
  if (!glCubeInit(cam, vision.getFrameSize())) return 1;
  glSetMirror(headset != nullptr);
  if (!glRhythmInit()) {
    std::cerr << "Impossible de charger les textures du jeu (../assets)." << std::endl;
    glCubeClose();
    return 1;
  }

  reva::RhythmGame game(beatmap.notes, beatmap.approach);
  reva::GameSession session(game);
  reva::AudioPlayer audio;
  double audioOffset = beatmap.audioOffset;
  if (beatmap.audio.empty() || !audio.loadMusic(beatmap.audio)) {
    audio.useMetronome(beatmap.bpm);
    audioOffset = 0.0;
  }

  // Son dans le casque : la musique et les sons de frappe lui sont envoyés à chaque
  // connexion, puis il suit l'horloge du jeu. Sans fichier audio (métronome), le son
  // reste sur le PC.
  const bool headsetMusic = headset && !beatmap.audio.empty() && !readFile(beatmap.audio).empty();
  const char* hitFiles[3] = {"../assets/hitsounds/drum-hitnormal.wav",
                             "../assets/hitsounds/drum-hitclap.wav",
                             "../assets/hitsounds/combobreak.mp3"};
  double lastClock = -1.0;
  bool pcMuted = false;

  reva::TrackingThread tracking(vision);
  reva::TrackResult last;
  bool debug = false;
  int seenHits = 0, seenMisses = 0;
  // Vue des notes : approche plus longue que celle de la map, les couloirs sont longs.
  double approach = std::max(beatmap.approach, 2.5);
  bool wideView = true;

  while (true) {
    // 1) Commandes clavier
    if (glPollPassthroughToggle()) glCubeToggleBackground();
    if (glPollTiltPlaneToggle()) glCubeToggleTiltPlane();
    if (glPollPauseToggle()) session.togglePause(reva::monotonicSec());
    if (glPollKey(GLFW_KEY_N)) tracking.recalibrate();
    if (glPollKey(GLFW_KEY_X)) tracking.flipX();
    if (glPollKey(GLFW_KEY_Y)) tracking.flipY();
    const bool later = glPollKey(GLFW_KEY_PAGE_UP), sooner = glPollKey(GLFW_KEY_PAGE_DOWN);
    if (later || sooner) {
      latency += later ? 0.005 : -0.005;
      std::cout << "Latence compensee : " << latency * 1000.0 << " ms (decalage moyen "
                << game.meanErrorMs() << " ms)" << std::endl;
    }
    // Début/Fin : notes visibles plus tôt (plus lentes) ou plus tard (plus rapides).
    const bool slower = glPollKey(GLFW_KEY_HOME) || glPollKey(GLFW_KEY_KP_ADD);
    const bool faster = glPollKey(GLFW_KEY_END) || glPollKey(GLFW_KEY_KP_SUBTRACT);
    if (slower || faster) {
      approach = std::min(6.0, std::max(0.75, approach + (slower ? 0.25 : -0.25)));
      std::cout << "Approche des notes : " << approach << " s" << std::endl;
    }
    if (glPollKey(GLFW_KEY_V)) {
      wideView = !wideView;
      std::cout << "Notes : " << (wideView ? "depuis les bords de la vue" : "depuis le bord de la feuille") << std::endl;
    }
    if (glPollKey(GLFW_KEY_D)) {
      debug = !debug;
      if (!debug) cv::destroyAllWindows();
    }
    if (glPollKey(GLFW_KEY_H)) {
      game.setMode(game.mode() == reva::RhythmGame::Position ? reva::RhythmGame::Tap
                                                              : reva::RhythmGame::Position);
      std::cout << "Mode : " << modeName(game) << std::endl;
      session.restart();
      seenHits = seenMisses = 0;
    }
    if (glRhythmPollReset()) {
      session.restart();
      seenHits = seenMisses = 0;
    }

    // 2) Dernière image analysée (s'il y en a une nouvelle)
    reva::TrackResult fresh;
    if (tracking.poll(fresh)) {
      last = std::move(fresh);
      glCubeSetBackground(last.frame);
      session.onTracking(last.found, last.tilt.calibrated(), last.time);
      if (headset) headset->sendPose(last.frameId, last.found, last.rvec, last.tvec);
      if (std::getenv("REVA_POSE_DEBUG")) {
        static int n = 0;
        if (n++ % 15 == 0)
          std::cout << "[pose] image " << last.frameId << (last.found ? " trouvee" : " absente")
                    << " age " << (int)((reva::monotonicSec() - last.time) * 1000) << " ms"
                    << std::endl;
      }
      if (debug) showDebug(last, cam);
    } else if (tracking.ended()) {
      break;
    }
    if (debug) cv::waitKey(1);

    // 3) Jeu. Les taps d'abord : ils sont datés, donc toujours jugés avant les Miss.
    const double now = reva::monotonicSec();
    session.setLatency(latency);
    using Session = reva::GameSession;
    for (const reva::TapEvent& t : tracking.takeTaps()) {
      if (t.press) session.tap(t.dir, t.time, latency, Session::Tilt);
      else session.release(t.dir, t.time, latency, Session::Tilt);
    }
    int dir;
    bool press;
    while (glRhythmPollTap(&dir, &press)) {
      if (press) session.tap(dir, now, 0.0, Session::Keyboard);
      else session.release(dir, now, 0.0, Session::Keyboard);
    }
    session.update(now);

    // 4) Son
    audio.sync(session.songTime(now) + audioOffset,
               session.phase() == reva::GameSession::Play && session.clock().running(now));
    const int strong = game.count(reva::Perfect) + game.count(reva::Great);
    const int hits = strong + game.count(reva::Good) + game.count(reva::Bad);
    const bool strongHit = game.lastJudgement() <= reva::Great;
    if (hits > seenHits) audio.playHit(strongHit);
    if (game.count(reva::Miss) > seenMisses) audio.playMiss();
    if (headsetMusic) {
      if (headset->takeConnected()) {
        char head[64];
        const std::string music = readFile(beatmap.audio);
        std::snprintf(head, sizeof(head), "A %zu %.4f\n", music.size(), audioOffset);
        headset->sendReliable(head + music);
        for (int i = 0; i < 3; ++i) {
          const std::string sfx = readFile(hitFiles[i]);
          std::snprintf(head, sizeof(head), "W %d %zu\n", i, sfx.size());
          if (!sfx.empty()) headset->sendReliable(head + sfx);
        }
        lastClock = -1.0;
      }
      if (hits > seenHits) headset->sendReliable(strongHit ? "S 1\n" : "S 0\n");
      if (game.count(reva::Miss) > seenMisses) headset->sendReliable("S 2\n");
      if (now - lastClock >= 0.05) {
        lastClock = now;
        headset->sendClock(session.songTime(now),
                           session.phase() == Session::Play && session.clock().running(now));
      }
      const bool mute = headset->connected() && !keepPcSound;
      if (mute != pcMuted) {
        audio.setVolume(mute ? 0.f : 1.f);
        pcMuted = mute;
        std::cout << (mute ? "Son : dans le casque" : "Son : sur le PC") << std::endl;
      }
    }
    seenHits = hits;
    seenMisses = game.count(reva::Miss);

    // 5) Casque : il reçoit l'image du jeu dessinée par la fenêtre (miroir)
    MirrorFrame mirror;
    if (headset && glPollMirrorFrame(mirror))
      headset->sendMirror(mirror.rgba, mirror.regionW, mirror.regionH);

    // 6) Rendu (et image miroir pour le casque, relue à la prochaine boucle)
    glRhythmSetView(approach, wideView);
    glCubeSetGame(&game, &last.tilt, last.sheet, session.songTime(now));
    glSetHud(hudFor(session, game, last, now));
    if (!glCubeDraw(last.found, last.rvec, last.tvec)) break;
  }

  glCubeClose();
  return 0;
}
