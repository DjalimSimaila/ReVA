// Tests sans dépendance : code de retour non nul si un CHECK échoue.
#include <cmath>
#include <cstdio>
#include <opencv2/core.hpp>
#include "cv_compat.hpp"  // calib3d (OpenCV 4) ou 3d/geometry (OpenCV 5)

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "ai/policy.hpp"
#include <chrono>
#include <thread>

#include "game/duel.hpp"
#include "game/leaderboard.hpp"
#include "game/mapCatalog.hpp"
#include "game/menu.hpp"
#include "game/lanes.hpp"
#include "game/session.hpp"
#include "net/duelLink.hpp"
#include "pose/pose.hpp"
#include "pose/tilt.hpp"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("ECHEC %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

// rightDeg > 0 : le bord droit (écran) s'éloigne. upDeg > 0 : le bord haut s'éloigne.
static cv::Mat sheetRvec(double rightDeg, double upDeg) {
  const double d = CV_PI / 180.0;
  cv::Mat A, U, rvec;
  cv::Rodrigues(cv::Vec3d(0, -rightDeg * d, 0), A);
  cv::Rodrigues(cv::Vec3d(-upDeg * d, 0, 0), U);
  const cv::Mat facing = cv::Mat(cv::Matx<double,3,3>(1, 0, 0, 0, -1, 0, 0, 0, -1));
  cv::Rodrigues(cv::Mat(A * U * facing), rvec);
  return rvec;
}

static void calibrate(reva::TiltDetector& t, double& now, double right = 0, double up = 0) {
  for (int i = 0; i < 40; ++i) t.update(sheetRvec(right, up), now += 1 / 30.0);
}

static void testTilt() {
  // Vérifie d'abord le montage : bord droit plus loin (z plus grand) quand right > 0.
  cv::Mat R;
  cv::Rodrigues(sheetRvec(20, 0), R);
  CHECK(R.at<double>(2, 0) > 0.3);
  cv::Rodrigues(sheetRvec(0, 20), R);
  CHECK(R.at<double>(2, 1) > 0.3);

  const double poses[4][2] = {{0, 20}, {0, -20}, {-20, 0}, {20, 0}};  // up down left right
  for (int neutral = 0; neutral < 2; ++neutral)
    for (int d = 0; d < 4; ++d) {
      const double n = neutral ? 12.0 : 0.0;  // neutre penché : ne doit rien activer
      reva::TiltDetector t;
      double now = 0;
      calibrate(t, now, 0, n);
      CHECK(t.calibrated());
      CHECK(t.activeDir() == -1);
      for (int i = 0; i < 30; ++i) t.update(sheetRvec(poses[d][0], poses[d][1] + n), now += 1 / 30.0);
      CHECK(t.activeDir() == d);
      const auto taps = t.takeTaps();
      CHECK(taps.size() == 1 && taps[0].dir == d);
    }

  // Hystérésis : osciller autour de 10 deg ne donne qu'un tap.
  {
    reva::TiltDetector t;
    double now = 0;
    calibrate(t, now);
    for (int i = 0; i < 90; ++i) t.update(sheetRvec(10 + (i % 6 < 3 ? 1.5 : -1.5), 0), now += 1 / 30.0);
    CHECK(t.takeTaps().size() == 1);
  }
  // Diagonale : aucune direction.
  {
    reva::TiltDetector t;
    double now = 0;
    calibrate(t, now);
    for (int i = 0; i < 30; ++i) t.update(sheetRvec(i * 0.6, i * 0.6), now += 1 / 30.0);
    CHECK(t.takeTaps().empty());
  }
  // Feuille perdue : relâche. Feuille qui bouge : pas de calibration.
  {
    reva::TiltDetector t;
    double now = 0;
    calibrate(t, now);
    for (int i = 0; i < 15; ++i) t.update(sheetRvec(20, 0), now += 1 / 30.0);
    CHECK(t.active(3));
    for (int i = 0; i < 15; ++i) t.lost(now += 1 / 30.0);
    CHECK(t.activeDir() == -1);

    reva::TiltDetector m;
    for (int i = 0; i < 60; ++i) m.update(sheetRvec(30 * std::sin(i * 0.3), 0), now += 1 / 30.0);
    CHECK(!m.calibrated());
  }
  // Latence d'un geste 0 -> 20 deg en 150 ms, date de tap interpolée vs vraie.
  {
    reva::TiltDetector t;
    double now = 0;
    calibrate(t, now);
    const double start = now;
    for (int i = 0; i < 20; ++i) {
      now += 1 / 30.0;
      t.update(sheetRvec(std::min(20.0, (now - start) / 0.150 * 20.0), 0), now);
    }
    const auto taps = t.takeTaps();
    CHECK(taps.size() == 1);
    if (!taps.empty()) {
      const double lag = taps[0].time - (start + 0.075);
      std::printf("latence du filtre : %.0f ms\n", lag * 1000);
      CHECK(lag > -0.01 && lag < 0.05);
    }
  }
}

static void testPose() {
  CameraParams cam;
  cam.K = cv::Mat(cv::Matx<double,3,3>(600, 0, 320, 0, 600, 240, 0, 0, 1));
  cam.dist = cv::Mat::zeros(1, 5, CV_64F);
  cv::RNG rng(3);
  cv::Mat prevR, prevT;
  int bad = 0, wrongFrame = 0;
  for (int i = 0; i < 1000; ++i) {
    const bool portrait = i >= 500;
    if (i == 500) prevR.release();
    const SheetFrame sheet{portrait ? 210.f : 297.f, portrait ? 297.f : 210.f};
    const double right = 30 * std::sin(i * 0.1), up = 20 * std::sin(i * 0.037);
    const cv::Mat truth = sheetRvec(right, up);
    std::vector<cv::Point2f> px;
    cv::projectPoints(a4ObjectPoints(sheet.w, sheet.h), truth, cv::Vec3d(40, 30, 600),
                      cam.K, cam.dist, px);
    for (auto& p : px) p += cv::Point2f((float)rng.gaussian(0.5), (float)rng.gaussian(0.5));
    if (chooseSheetFrame(px, cam).w != sheet.w) ++wrongFrame;
    cv::Mat r, t;
    CHECK(estimatePose(px, cam, r, t, nullptr, prevR.empty() ? nullptr : &prevR,
                       prevR.empty() ? nullptr : &prevT, sheet));
    cv::Mat Ra, Rb;
    cv::Rodrigues(r, Ra);
    cv::Rodrigues(truth, Rb);
    if ((Ra.dot(Rb) - 1) / 2 < std::cos(10 * CV_PI / 180)) ++bad;
    prevR = r;
    prevT = t;
  }
  std::printf("pose : %d/1000 a plus de 10 deg, %d/1000 mauvais portrait/paysage\n", bad, wrongFrame);
  CHECK(bad <= 5);
  CHECK(wrongFrame == 0);
}

static std::vector<reva::Note> notes() {
  return {{1.0, 0, false}, {2.0, 3, false}};
}

static void testSession() {
  using S = reva::GameSession;
  reva::RhythmGame g(notes(), 1.5, reva::RhythmGame::Tap);
  S s(g);
  double now = 100.0;
  auto step = [&](double until, bool found) {
    while (now < until) {
      now += 0.02;
      s.onTracking(found, true, now);
      s.update(now);
    }
  };
  step(100.1, true);
  CHECK(s.phase() == S::Play);
  const double t0 = now - s.songTime(now);  // date du temps musical 0

  // Tap daté 60 ms en retard, compensé : Perfect, même s'il arrive après coup.
  step(t0 + 1.12, true);
  s.tap(0, t0 + 1.06, 0.06, S::Tilt);
  s.release(0, t0 + 1.11, 0.06, S::Tilt);
  CHECK(g.count(reva::Perfect) == 1);

  // Feuille perdue à 1.5 : aucun Miss, la partie attend à 1.5.
  step(t0 + 1.5, true);
  step(t0 + 5.0, false);
  CHECK(s.phase() == S::Lost);
  CHECK(g.count(reva::Miss) == 0);
  CHECK(std::fabs(s.songTime(now) - 1.5) < 0.05);

  // Retour, décompte, puis la seconde note passe : Miss, et fin.
  step(now + 0.7, true);
  CHECK(s.phase() == S::Play);
  CHECK(s.clock().countdown(now) > 0.5);
  step(now + 4.5, true);
  CHECK(g.count(reva::Miss) == 1);
  CHECK(s.phase() == S::Finished);

  s.restart();
  CHECK(s.phase() == S::WaitSheet && g.score() == 0);

  // Pause : le temps se fige, et un tap pendant la pause ne compte pas.
  step(now + 0.1, true);
  step(now + 2.5, true);
  s.togglePause(now);
  const double frozen = s.songTime(now);
  s.tap(0, now, 0.0, S::Keyboard);
  step(now + 3.0, true);
  CHECK(s.phase() == S::Paused && std::fabs(s.songTime(now) - frozen) < 1e-9);
  s.togglePause(now);
  CHECK(s.phase() == S::Play);

  // Échec : PV à zéro.
  std::vector<reva::Note> many;
  for (int i = 0; i < 30; ++i) many.push_back({0.1 * i, 0, false});
  reva::RhythmGame g2(many, 1.5, reva::RhythmGame::Tap);
  S s2(g2);
  now = 10.0;
  while (now < 20.0) {
    now += 0.02;
    s2.onTracking(true, true, now);
    s2.update(now);
  }
  CHECK(s2.phase() == S::Failed);
}

static void testHolds() {
  using G = reva::RhythmGame;
  const std::vector<reva::Note> hold = {{1.0, 0, false, 2.0}};
  auto run = [](G& g, double from, double to) {
    for (double t = from; t <= to; t += 0.01) g.update(t);
  };
  auto start = [&](G& g) { run(g, 0, 1.0); g.tap(0, 1.0); };

  { G g(hold, 1.5, G::Tap); start(g); run(g, 1.0, 1.9);           // tenu jusqu'au bout
    CHECK(g.notes()[0].holding && !g.finished());
    run(g, 1.9, 2.1); CHECK(g.count(reva::Perfect) == 2 && g.finished()); }
  { G g(hold, 1.5, G::Tap); start(g); run(g, 1.0, 1.4); g.release(0, 1.4); run(g, 1.4, 2.1);  // trop tôt
    CHECK(g.count(reva::Miss) == 1 && g.count(reva::Perfect) == 1 && g.combo() == 0); }
  { G g(hold, 1.5, G::Tap); start(g); g.release(0, 1.4); run(g, 1.4, 1.5); g.tap(0, 1.5);     // repris
    run(g, 1.5, 2.1); CHECK(g.count(reva::Perfect) == 2); }
  { G g(hold, 1.5, G::Tap); start(g); g.release(0, 1.82); run(g, 1.82, 2.1);                  // un peu tôt
    CHECK(g.count(reva::Good) == 1 && g.count(reva::Miss) == 0); }
  { G g(hold, 1.5, G::Tap); run(g, 0, 2.1);                                                   // jamais pris
    CHECK(g.count(reva::Miss) == 2 && g.hp() == 92 && g.finished()); }
  { G g(hold, 1.5, G::Tap); start(g); g.release(3, 1.4); run(g, 1.4, 2.1);                    // autre direction
    CHECK(g.count(reva::Perfect) == 2); }
  { G g(hold, 1.5, G::Tap); start(g); g.reset(); CHECK(!g.notes()[0].holding && !g.finished()); }

  // Pause pendant un hold : tenu à la reprise -> Perfect ; relâché en pause -> Miss.
  // Feuille perdue : rembobinée, rien n'est cassé si on reprend pendant le décompte.
  using S = reva::GameSession;
  for (int mode = 0; mode < 4; ++mode) {
    G g(hold, 1.5, G::Tap);
    S s(g);
    double now = 50.0;
    auto step = [&](double until, bool found) {
      while (now < until) { now += 0.02; s.onTracking(found, true, now); s.update(now); }
    };
    step(50.1, true);
    const double t0 = now - s.songTime(now);
    step(t0 + 1.0, true);
    s.tap(0, now, 0.0, S::Tilt);
    step(t0 + 1.4, true);
    if (mode < 2) {
      s.togglePause(now);
      if (mode == 1) s.release(0, now + 0.1, 0.0, S::Tilt);
      step(now + 1.0, true);
      s.togglePause(now);
    } else {
      step(now + 0.3, false);
      s.release(0, now, 0.0, S::Tilt);
      step(now + 1.0, false);
      CHECK(s.phase() == S::Lost && g.notes()[0].holding);
      step(now + 0.8, true);
      if (mode == 2) s.tap(0, now, 0.0, S::Tilt);
    }
    step(now + 4.0, true);
    CHECK(g.count(reva::Miss) == (mode % 2));
    CHECK(g.count(reva::Perfect) == (mode % 2 ? 1 : 2));
    CHECK(s.phase() == S::Finished);
  }
  // Clavier + tilt ensemble : relâcher l'un ne relâche pas.
  { G g(hold, 1.5, G::Tap); S s(g); double now = 50.0;
    auto step = [&](double until) { while (now < until) { now += 0.02; s.onTracking(true, true, now); s.update(now); } };
    step(50.1);
    const double t0 = now - s.songTime(now);
    step(t0 + 1.0);
    s.tap(0, now, 0, S::Tilt);
    s.tap(0, now, 0, S::Keyboard);
    s.release(0, now, 0, S::Keyboard);
    step(t0 + 2.5);
    CHECK(g.count(reva::Perfect) == 2); }
}

static void testNoteEvents() {
  using G = reva::RhythmGame;
  // Tap exact : un événement de tête Perfect avec le bon index et la bonne direction.
  { G g({{1.0, 0, false}}, 1.5, G::Tap);
    for (double t = 0; t < 1.0; t += 0.01) g.update(t);
    g.tap(0, 1.0);
    const auto ev = g.takeNoteEvents();
    CHECK(ev.size() == 1);
    if (!ev.empty()) {
      CHECK(ev[0].note == 0 && ev[0].dir == 0 && ev[0].judgement == reva::Perfect);
      CHECK(!ev[0].tail && std::fabs(ev[0].time - 1.0) < 1e-9 && std::fabs(ev[0].error) < 1e-9);
    }
    CHECK(g.takeNoteEvents().empty());  // la file est vidée
  }
  // Hold : tête puis queue, la queue est marquée tail.
  { G g({{1.0, 2, false, 2.0}}, 1.5, G::Tap);
    for (double t = 0; t < 1.0; t += 0.01) g.update(t);
    g.tap(2, 1.0);
    for (double t = 1.0; t <= 2.1; t += 0.01) g.update(t);
    const auto ev = g.takeNoteEvents();
    CHECK(ev.size() == 2);
    if (ev.size() == 2) CHECK(!ev[0].tail && ev[1].tail && ev[1].note == 0);
  }
  // Note manquée : un événement Miss avec l'erreur positive (en retard).
  { G g({{1.0, 3, false}}, 1.5, G::Tap);
    for (double t = 0; t <= 1.5; t += 0.01) g.update(t);
    const auto ev = g.takeNoteEvents();
    CHECK(ev.size() == 1);
    if (ev.size() == 1) {
      CHECK(ev[0].judgement == reva::Miss && ev[0].dir == 3 && !ev[0].tail && ev[0].error > 0);
    }
  }
  // Hold jamais attrapé : tête et queue ratées (deux événements, un seul malus de PV).
  { G g({{1.0, 0, false, 1.5}}, 1.5, G::Tap);
    for (double t = 0; t <= 1.5; t += 0.01) g.update(t);
    const auto ev = g.takeNoteEvents();
    CHECK(ev.size() == 2 && ev[0].judgement == reva::Miss && ev[1].tail && g.hp() == 92);
  }
}

static void testTiltRelease() {
  reva::TiltDetector t;
  double now = 0;
  calibrate(t, now);
  for (int i = 0; i < 20; ++i) t.update(sheetRvec(20, 0), now += 1 / 30.0);
  for (int i = 0; i < 20; ++i) t.update(sheetRvec(0, 0), now += 1 / 30.0);
  const auto ev = t.takeTaps();
  CHECK(ev.size() == 2 && ev[0].press && !ev[1].press && ev[1].dir == 3);
  // Passage direct gauche -> droite : relâchement puis appui.
  for (int i = 0; i < 20; ++i) t.update(sheetRvec(-20, 0), now += 1 / 30.0);
  for (int i = 0; i < 20; ++i) t.update(sheetRvec(20, 0), now += 1 / 30.0);
  const auto e2 = t.takeTaps();
  CHECK(e2.size() == 3 && e2[0].press && !e2[1].press && e2[1].dir == 2 && e2[2].dir == 3);
  // N (recalibrer) et feuille perdue relâchent aussi.
  t.recalibrate();
  const auto e3 = t.takeTaps();
  CHECK(e3.size() == 1 && !e3[0].press);
}

static void testLanes() {
  for (int d = 0; d < 4; ++d) {
    const reva::Vec2f o = reva::laneOutward(d);
    const reva::Vec2f c = reva::lanePoint(d, 500.f, 0.0), s = reva::lanePoint(d, 500.f, 1.0);
    CHECK(std::fabs(c.x) + std::fabs(c.y) < 1e-6);
    CHECK(std::fabs(s.x * o.x + s.y * o.y - 500.f) < 1e-3);
    const reva::Vec2f past = reva::lanePoint(d, 500.f, -0.1);  // ratée : au-delà du centre
    CHECK(past.x * o.x + past.y * o.y < 0.f);
  }
  CHECK(reva::laneEdge(0, 148.5f, 105.f) == 105.f && reva::laneEdge(3, 148.5f, 105.f) == 148.5f);
  // Vue de 400 x 300 centrée sur la feuille : les couloirs sortent à ses bords.
  auto inView = [](float x, float y) { return std::fabs(x) <= 200.f && std::fabs(y) <= 150.f; };
  CHECK(std::fabs(reva::viewReach(3, 148.5f, 1.f, 2000.f, inView) - 200.5f) < 1.f);
  CHECK(std::fabs(reva::viewReach(1, 105.f, 1.f, 2000.f, inView) - 151.f) < 1.f);
  // Jamais hors champ (feuille rasante) : plafonné.
  CHECK(reva::viewReach(0, 105.f, 10.f, 900.f, [](float, float) { return true; }) == 900.f);
}

static void testPositionMode() {
  using G = reva::RhythmGame;
  auto run = [](G& g, double from, double to) {
    for (double t = from; t <= to; t += 0.01) g.update(t);
  };
  // Penché avant la note, et on reste penché : chaque note de ce côté est un Perfect.
  { G g({{1.0, 3, false}, {1.2, 3, false}, {1.4, 3, false}});
    run(g, 0, 0.5); g.tap(3, 0.5); run(g, 0.5, 2.0);
    CHECK(g.count(reva::Perfect) == 3 && g.finished()); }
  // Arrivé 120 ms après la note : jugé sur le retard (Good).
  { G g({{1.0, 0, false}});
    run(g, 0, 1.11); g.tap(0, 1.12); run(g, 1.12, 2.0);
    CHECK(g.count(reva::Good) == 1 && g.count(reva::Miss) == 0); }
  // Mauvais côté : Miss.
  { G g({{1.0, 0, false}});
    g.tap(2, 0.5); run(g, 0, 2.0);
    CHECK(g.count(reva::Miss) == 1); }
  // Relâché avant la note : il faut être penché au moment où elle arrive.
  { G g({{1.0, 0, false}});
    g.tap(0, 0.3); g.release(0, 0.6); run(g, 0, 2.0);
    CHECK(g.count(reva::Miss) == 1); }
  // Hold : penché avant la tête et tenu jusqu'à la queue.
  { G g({{1.0, 1, false, 2.0}});
    g.tap(1, 0.5); run(g, 0, 2.2);
    CHECK(g.count(reva::Perfect) == 2 && g.finished()); }
  // Changer de mode remet la partie à zéro.
  { G g({{1.0, 0, false}});
    g.tap(0, 0.5); run(g, 0, 2.0); g.setMode(G::Tap);
    CHECK(g.mode() == G::Tap && g.score() == 0 && !g.finished()); }
  // Via la session (état tenu synchronisé à chaque image).
  { using S = reva::GameSession;
    G g({{1.0, 2, false}, {1.5, 2, false}});
    S s(g);
    double now = 10.0;
    auto step = [&](double until) { while (now < until) { now += 0.02; s.onTracking(true, true, now); s.update(now); } };
    step(10.1);
    const double t0 = now - s.songTime(now);
    step(t0 + 0.5);
    s.tap(2, now, 0.06, S::Tilt);
    step(t0 + 3.0);
    CHECK(g.count(reva::Perfect) == 2 && s.phase() == S::Finished); }
}

// Calibration sans image_width/image_height (YAML du sujet, 1280x720) appliquée à des
// images de travail réduites : K doit suivre la réduction.
static void testCalibrationScale() {
  const char* path = "reva_test_camera.yaml";
  {
    cv::FileStorage fs(path, cv::FileStorage::WRITE);
    fs << "camera_matrix" << cv::Mat(cv::Matx<double,3,3>(884, 0, 640, 0, 884, 360, 0, 0, 1));
    fs << "distortion_coefficients" << cv::Mat::zeros(1, 5, CV_64F);
  }
  CameraParams cam;
  CHECK(loadCameraParams(path, cam, cv::Size(640, 360), false));
  CHECK(std::fabs(cam.K.at<double>(0, 0) - 442.0) < 1e-6);
  CHECK(std::fabs(cam.K.at<double>(0, 2) - 320.0) < 1e-6);
  CHECK(std::fabs(cam.K.at<double>(1, 2) - 180.0) < 1e-6);
  // Vue miroir : cx' = W - cx (ici inchangé, le point principal est centré).
  CHECK(loadCameraParams(path, cam, cv::Size(640, 360), true));
  CHECK(std::fabs(cam.K.at<double>(0, 2) - 320.0) < 1e-6);
  std::remove(path);
  CHECK(!loadCameraParams("fichier_absent.yaml", cam, cv::Size(640, 360), false));
}

// Politique à une couche, écrite au format de tools/train.py:write_bin.
// droite = 1 (x tilt=30°) si la prochaine note vient de la droite, sinon 0 ; haut = dt.
static std::string writeTestPolicy() {
  const std::string path = "reva_test_policy.bin";
  std::ofstream out(path, std::ios::binary);
  auto u32 = [&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
  auto f32 = [&](float v) { out.write(reinterpret_cast<const char*>(&v), 4); };
  out.write("REVA", 4);
  u32(1); u32(1);
  u32(reva::TiltPolicy::INPUTS); u32(2);
  for (int o = 0; o < 2; ++o)
    for (int i = 0; i < reva::TiltPolicy::INPUTS; ++i)
      f32((o == 0 && i == 2 + 3) || (o == 1 && i == 1) ? 1.0f : 0.0f);
  f32(0.0f); f32(0.0f);
  return path;
}

static void testPolicy() {
  reva::TiltPolicy p;
  std::string err;
  CHECK(!p.loadWeights("fichier_absent.bin", &err) && !err.empty());
  CHECK(p.loadWeights(writeTestPolicy(), &err));
  // Observation : notes non jugées seulement, dt relatif, one-hot, hold, zéro au-delà.
  std::vector<reva::Note> notes = {{1.0, 0, true}, {2.0, 3, false, 2.5}, {3.0, 1, false}};
  p.observe(notes, 1.0);
  const auto& x = p.input();
  const int N = reva::TiltPolicy::PER_NOTE;
  CHECK(x[0] == 1.0f && std::fabs(x[1] - 0.5f) < 1e-6f && x[2 + 3] == 1.0f &&
        std::fabs(x[6] - 0.5f) < 1e-6f);
  CHECK(x[N] == 1.0f && std::fabs(x[N + 1] - 1.0f) < 1e-6f && x[N + 2 + 1] == 1.0f);
  CHECK(x[2 * N] == 0.0f && x[2 * N + 1] == 0.0f);
  double r, u;
  p.act(r, u);
  CHECK(std::fabs(r - 30.0) < 1e-4 && std::fabs(u - 15.0) < 1e-4);
  // Redémarrage : les notes sont dé-jugées, le curseur repart du début.
  notes[0].judged = false;
  p.observe(notes, 0.0);
  CHECK(p.input()[2 + 0] == 1.0f);

  // Bout en bout : l'IA (droite quand la note vient de la droite) joue en mode Position.
  using S = reva::GameSession;
  reva::RhythmGame g({{1.0, 3, false}, {2.0, 3, false}, {3.0, 3, false}}, 1.5,
                     reva::RhythmGame::Position);
  S s(g);
  reva::TiltPolicy ai;
  CHECK(ai.loadWeights(writeTestPolicy()));
  reva::TiltDetector tilt;
  double now = 100.0;
  while (s.phase() != S::Finished && now < 120.0) {
    now += 1 / 60.0;
    s.onTracking(true, true, now);
    double right = 0, up = 0;
    if (s.phase() == S::Play) {
      ai.observe(g.notes(), s.songTime(now));
      ai.act(right, up);
      up = 0;  // seul l'axe droite compte ici
    }
    tilt.feed(right, up, now);
    for (const reva::TapEvent& t : tilt.takeTaps()) {
      if (t.press) s.tap(t.dir, t.time, 0.0, S::Ai);
      else s.release(t.dir, t.time, 0.0, S::Ai);
    }
    s.update(now);
  }
  CHECK(s.phase() == S::Finished);
  CHECK(g.count(reva::Miss) == 0 && g.judgedCount() == 3);
}

static void testTiltFeed() {
  reva::TiltDetector t;
  double now = 0;
  t.feed(0, 0, now);
  CHECK(t.calibrated() && t.activeDir() == -1);
  t.feed(20, 0, now += 0.02);   // au-delà de enterDeg vers la droite
  CHECK(t.activeDir() == 3);
  t.feed(8, 0, now += 0.02);    // entre exitDeg et enterDeg : reste tenu (hystérésis)
  CHECK(t.activeDir() == 3);
  t.feed(0, -20, now += 0.02);  // vers le bas : relâche droite, appuie bas
  CHECK(t.activeDir() == 1);
  const auto taps = t.takeTaps();
  CHECK(taps.size() == 3 && taps[0].press && taps[0].dir == 3 && !taps[1].press &&
        taps[2].press && taps[2].dir == 1);
}

static void testDuel() {
  using namespace reva;
  // Message : aller-retour exact, rejet des lignes invalides.
  DuelState a;
  a.player = 2; a.ready = true; a.startAt = 1234.5; a.score = 4200; a.combo = 17; a.hp = 63;
  a.judged = 20; a.total = 40; a.finished = false; a.failed = true;
  DuelState b;
  CHECK(decodeDuel(encodeDuel(a), b));
  CHECK(b.player == 2 && b.ready && std::fabs(b.startAt - 1234.5) < 1e-6 && b.score == 4200 &&
        b.combo == 17 && b.hp == 63 && b.judged == 20 && b.total == 40 && !b.finished && b.failed);
  CHECK(!decodeDuel("n'importe quoi", b) && !decodeDuel("REVADUEL 1 3 0 0 0 0 0 0 0 0 0", b));

  // Départ : l'hôte fixe now + 3 s quand les deux sont prêts ; l'autre adopte cette date.
  DuelSync host(1), guest(2);
  DuelState hostSays, guestSays;
  hostSays.player = 1; guestSays.player = 2;
  double now = 500.0;
  CHECK(host.update(true, nullptr, now) < 0);            // pas d'adversaire vu
  CHECK(host.update(true, &guestSays, now) < 0);         // l'autre n'est pas prêt
  guestSays.ready = true;
  const double start = host.update(true, &guestSays, now);
  CHECK(std::fabs(start - (now + DuelSync::countdown)) < 1e-9);
  hostSays.ready = true; hostSays.startAt = start;
  CHECK(guest.update(true, &hostSays, now + 0.05) == start);
  CHECK(host.update(true, &guestSays, now + 1.0) == start);  // la date ne bouge plus
  // Une date déjà passée (partie précédente) n'est pas adoptée ; sortir du portillon remet à zéro.
  DuelSync late(2);
  CHECK(late.update(true, &hostSays, start + 1.0) < 0);
  CHECK(host.update(false, &guestSays, now + 2.0) < 0 && host.startAt() < 0);

  // Résultat : l'échec perd, sinon le meilleur score ; Pending tant que l'un joue.
  DuelState me, other;
  me.score = 100; other.score = 200;
  CHECK(duelResult(me, other) == DuelResult::Pending);
  me.finished = other.finished = true;
  CHECK(duelResult(me, other) == DuelResult::Loss);
  me.score = 200;
  CHECK(duelResult(me, other) == DuelResult::Draw);
  other.failed = true; other.finished = false; me.score = 50;
  CHECK(duelResult(me, other) == DuelResult::Win);

  // Liaison UDP : deux joueurs dans ce processus, chacun reçoit l'état de l'autre.
  DuelLink p1(1, 47310), p2(2, 47310);
  CHECK(p1.ok() && p2.ok());
  CHECK(!DuelLink(1, 47310).ok());  // port déjà pris
  DuelState s1; s1.player = 1; s1.score = 777;
  p1.send(s1);
  bool got = false;
  for (int i = 0; i < 100 && !got; ++i) {
    got = p2.poll(10.0);
    if (!got) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  CHECK(got && p2.peer().player == 1 && p2.peer().score == 777);
  CHECK(p2.peerAlive(11.0) && !p2.peerAlive(13.0) && !p1.hasPeer());
  p2.send(p2.peer());  // un état « du joueur 1 » renvoyé : ignoré (pas notre propre numéro)
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  CHECK(!p2.poll(20.0));

  // Portillon de la session : prête mais sans date, elle attend ; au départ commun, Play.
  using S = GameSession;
  RhythmGame g({{1.0, 0, false}}, 1.5, RhythmGame::Tap);
  S s(g);
  s.setGated(true);
  double t = 900.0;
  for (int i = 0; i < 20; ++i) { t += 0.02; s.onTracking(true, true, t); s.update(t); }
  CHECK(s.phase() == S::Calibrate && s.waitingAtGate());
  s.setStartAt(t + 1.0);
  for (int i = 0; i < 20; ++i) { t += 0.02; s.onTracking(true, true, t); s.update(t); }
  CHECK(s.phase() == S::Calibrate);  // pas encore l'heure
  for (int i = 0; i < 40; ++i) { t += 0.02; s.onTracking(true, true, t); s.update(t); }
  CHECK(s.phase() == S::Play && !s.waitingAtGate());
  // Le temps musical est calé sur la date commune : -lead-in à startAt.
  CHECK(std::fabs(s.songTime(900.0 + 0.02 * 20 + 1.0 + 0.02 * 20 + 0.0) - (-S::leadIn)) < 0.9);
  s.restart();
  CHECK(s.phase() == S::WaitSheet && s.startAt() < 0 && !s.waitingAtGate());
}

// Catalogue : info.json (modes explicites, hidden), dossier avec map.json, .json à la
// racine, chart cité par un info.json non listé deux fois.
static void testMapCatalog() {
  namespace fs = std::filesystem;
  const fs::path root = fs::temp_directory_path() / "reva_test_maps";
  fs::remove_all(root);
  for (const char* d : {"a", "b", "c", "h"}) fs::create_directories(root / d);
  const char* chart = "{\"notes\": [{\"t\": 1000, \"dir\": 0}]}";
  std::ofstream(root / "a" / "map.json") << chart;
  std::ofstream(root / "a" / "info.json") <<
      "{\"title\": \"Zeta \xC3\xA9t\xC3\xA9\", \"modes\": ["
      "{\"name\": \"Dur\", \"chart\": \"map.json\", \"approach_s\": 3},"
      "{\"name\": \"Facile\", \"chart\": \"../c/map.json\"},"
      "{\"name\": \"Absent\", \"chart\": \"nope.json\"}]}";
  std::ofstream(root / "b" / "map.json") << "{\"title\": \"Beta\", \"notes\": []}";
  std::ofstream(root / "c" / "map.json") << chart;
  std::ofstream(root / "h" / "map.json") << chart;
  std::ofstream(root / "h" / "info.json") << "{\"hidden\": true}";
  std::ofstream(root / "solo.json") << chart;
  std::ofstream(root / "notes.txt") << "pas une map";

  const std::vector<reva::MapEntry> maps = reva::scanMaps(root.string());
  CHECK(maps.size() == 3);  // Beta, solo, Zeta (c est un mode de Zeta, h masqué)
  if (maps.size() == 3) {
    CHECK(maps[0].title == "Beta");
    CHECK(maps[0].modes.size() == 1 && maps[0].modes[0].name == "Normal");
    CHECK(maps[1].title == "solo");
    CHECK(maps[2].title == "Zeta ete");
    CHECK(maps[2].modes.size() == 2);  // le chart absent est ignoré
    if (maps[2].modes.size() == 2) {
      CHECK(maps[2].modes[0].approach == 3.0);
      CHECK(maps[2].modes[1].chart.find("c/map.json") != std::string::npos);
      CHECK(maps[2].modes[1].chart.find("..") == std::string::npos);
    }
  }
  CHECK(reva::scanMaps((root / "absent").string()).empty());
  fs::remove_all(root);
}

static void testMenu() {
  reva::MapEntry a, b;
  a.title = "A";
  a.modes = reva::defaultModes("a.json");
  a.modes.push_back(a.modes[0]);
  a.modes[1].name = "Facile";
  b.title = "B";
  b.modes = reva::defaultModes("b.json");
  reva::Menu menu({a, b});
  CHECK(menu.screen() == reva::Menu::Title);
  CHECK(menu.gameplay() == reva::RhythmGame::Position);  // inclinaison par défaut
  menu.back();  // sans effet sur l'écran titre
  CHECK(menu.screen() == reva::Menu::Title);

  // Options : bascule inclinaison / tap, puis Retour.
  menu.down();
  CHECK(menu.confirm() == reva::Menu::None);
  CHECK(menu.screen() == reva::Menu::Options);
  menu.confirm();
  CHECK(menu.gameplay() == reva::RhythmGame::Tap);
  menu.confirm();
  CHECK(menu.gameplay() == reva::RhythmGame::Position);
  menu.down();
  menu.confirm();  // Retour
  CHECK(menu.screen() == reva::Menu::Title);

  menu.up();  // Options -> Démarrer
  CHECK(menu.confirm() == reva::Menu::None);
  CHECK(menu.screen() == reva::Menu::Maps);
  menu.up();  // boucle : dernière map
  CHECK(menu.selectedMap() && menu.selectedMap()->title == "B");
  CHECK(menu.confirm() == reva::Menu::Play);  // un seul mode : pas d'écran des modes
  CHECK(menu.screen() == reva::Menu::Maps);
  CHECK(menu.selectedMode() && menu.selectedMode()->chart == "b.json");
  menu.returnToModes();
  CHECK(menu.screen() == reva::Menu::Maps);

  menu.down();  // B -> A (deux modes)
  CHECK(menu.confirm() == reva::Menu::None);
  CHECK(menu.screen() == reva::Menu::Modes);
  menu.down();
  CHECK(menu.confirm() == reva::Menu::Play);
  CHECK(menu.selectedMode()->name == "Facile");
  bool marked = false;
  for (const std::string& l : menu.lines()) marked |= l == "> Facile <";
  CHECK(marked);
  menu.returnToModes();
  CHECK(menu.screen() == reva::Menu::Modes);
  menu.back();
  menu.back();
  CHECK(menu.screen() == reva::Menu::Title);
  menu.up();  // Démarrer -> Quitter
  CHECK(menu.confirm() == reva::Menu::Quit);

  // Liste longue : fenêtre glissante avec "..." et curseur toujours visible.
  std::vector<reva::MapEntry> many(20, b);
  for (int i = 0; i < 20; ++i) many[i].title = "M" + std::to_string(i);
  reva::Menu big(many);
  big.confirm();
  for (int i = 0; i < 10; ++i) big.down();
  const std::vector<std::string> lines = big.lines(5);
  int items = 0, dots = 0;
  bool cursor = false;
  for (const std::string& l : lines) {
    if (l == "...") ++dots;
    else if (l.size() >= 2 && l[0] == 'M') ++items;
    cursor |= l == "> M10 <";
  }
  CHECK(items == 4 && cursor && dots == 2);

  reva::Menu empty({});
  empty.confirm();
  CHECK(empty.confirm() == reva::Menu::None);  // aucune map : reste sur la liste
  CHECK(empty.screen() == reva::Menu::Maps);
}

// Écran Classements : un élément par chart, lignes demandées à l'ouverture.
static void testMenuScores() {
  reva::MapEntry a, b;
  a.title = "A";
  a.modes = reva::defaultModes("a.json");
  a.modes.push_back({"Facile", "a2.json", 0.0});
  b.title = "B";
  b.modes = reva::defaultModes("b.json");
  reva::Menu menu({a, b});
  CHECK(menu.charts().size() == 3 && menu.charts()[1].title == "A - Facile" &&
        menu.charts()[2].title == "B");
  std::string asked;
  menu.setScoreProvider([&](const std::string& chart) {
    asked = chart;
    return std::vector<std::string>{"1. LEO"};
  });
  menu.down();
  menu.down();
  menu.confirm();
  CHECK(menu.screen() == reva::Menu::ScoreMaps);
  menu.down();
  CHECK(menu.confirm() == reva::Menu::None);
  CHECK(menu.screen() == reva::Menu::Scores && asked == "a2.json");
  menu.down();  // sans effet
  bool shown = false;
  for (const std::string& l : menu.lines()) shown |= l == "1. LEO";
  CHECK(shown);
  menu.back();
  CHECK(menu.screen() == reva::Menu::ScoreMaps);
  menu.back();
  CHECK(menu.screen() == reva::Menu::Title);

  reva::Menu empty({});
  empty.down();
  empty.down();
  empty.confirm();
  CHECK(empty.confirm() == reva::Menu::None && empty.screen() == reva::Menu::ScoreMaps);
}

static void testLeaderboard() {
  namespace fs = std::filesystem;
  using L = reva::Leaderboard;
  const fs::path dir = fs::temp_directory_path() / "reva_test_scores";
  fs::remove_all(dir);
  fs::create_directories(dir / "maps" / "x");
  const std::string file = (dir / "scores.csv").string();
  auto entry = [](const char* map, const char* pseudo, int score) {
    reva::ScoreEntry e;
    e.map = map;
    e.title = "Titre; \"x\"";
    e.pseudo = pseudo;
    e.score = score;
    e.accuracy = 98.5;
    e.maxCombo = 12;
    e.misses = 3;
    e.control = "Tap";
    return e;
  };
  {
    L board(file);
    CHECK(board.ranking("x").empty() && !fs::exists(file));
    CHECK(board.add(entry("x", "Lea", 100)));
    CHECK(board.add(entry("x", "Tom", 300)));
    CHECK(board.add(entry("x", "LEA", 200)));  // même pseudo, meilleur score
    CHECK(board.add(entry("x", "", 50)));
    CHECK(board.add(entry("x", "  ", 40)));    // anonymes : toutes les parties
    CHECK(board.add(entry("y", "Tom", 999)));  // autre map : autre classement
  }
  {
    // Fichier réenregistré sans fin de ligne, avec une ligne abîmée.
    std::ofstream(file, std::ios::binary | std::ios::app) << "n'importe quoi\r\nx;T;Zoe;250";
    L board(file);  // nouvelle session
    const std::vector<reva::ScoreEntry> r = board.ranking("x");
    CHECK(r.size() == 5);
    if (r.size() == 5) {
      CHECK(r[0].pseudo == "Tom" && r[0].score == 300 && r[0].accuracy == 98.5);
      CHECK(r[0].maxCombo == 12 && r[0].misses == 3 && r[0].control == "Tap");
      CHECK(!r[0].date.empty());
      CHECK(r[1].pseudo == "Zoe" && r[2].pseudo == "LEA" && r[2].score == 200);
      CHECK(r[3].pseudo == L::anonymous && r[4].pseudo == L::anonymous);
    }
    CHECK(board.ranking("y").size() == 1);
    CHECK(board.add(entry("x", "Max", 10)));  // pas collé à la ligne de Zoe
    CHECK(board.ranking("x").size() == 6);
    const std::vector<std::string> l = board.lines("x", 2, "max ");
    CHECK(l.size() == 4 && l[0] == "1. Tom   300   98.5 %" && l[2] == "..." &&
          l[3] == "> 6. Max   10   98.5 % <");
    CHECK(board.lines("z", 5).size() == 1);
  }
  {
    // Écriture impossible (dossier absent), puis de nouveau possible : rien n'est perdu.
    const fs::path late = dir / "late";
    L board((late / "s.csv").string());
    CHECK(!board.add(entry("x", "Lea", 1)));
    CHECK(board.ranking("x").size() == 1);
    fs::create_directories(late);
    CHECK(board.add(entry("x", "Tom", 2)));
    CHECK(L((late / "s.csv").string()).ranking("x").size() == 2);
  }

  const std::string maps = (dir / "maps").string();
  CHECK(L::mapId(maps + "/x/../x/map.json", maps) == "x/map.json");
  CHECK(L::mapId((dir / "autre.json").string(), maps).find("autre.json") != std::string::npos);

  std::string p;
  L::type(p, "-=L\xC3\xA9" "a;");
  CHECK(p == "Lea");
  L::type(p, "\b-1");
  CHECK(p == "Le-1");
  L::type(p, "\b\b\b\b\b\b");
  CHECK(p.empty());
  L::type(p, "abcdefghijklmnopqrstuvwxyz");
  CHECK((int)p.size() == L::maxPseudo);
  fs::remove_all(dir);
}

int main() {
  testLeaderboard();
  testMenuScores();
  testMapCatalog();
  testMenu();
  testCalibrationScale();
  testLanes();
  testPositionMode();
  testTilt();
  testTiltRelease();
  testHolds();
  testNoteEvents();
  testPose();
  testSession();
  testPolicy();
  testTiltFeed();
  testDuel();
  if (failures == 0) std::printf("OK\n");
  return failures ? 1 : 0;
}
