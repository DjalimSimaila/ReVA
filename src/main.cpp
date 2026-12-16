/**
 * @file main.cpp
 * @brief Point d'entrée : boucle principale (commandes, suivi, jeu, son, casque, rendu).
 *
 * Usage : voir printUsage() ou le README. Les erreurs fatales sont des reva::Error
 * attrapées dans main(), qui renvoie le code de sortie propre à chaque type.
 */
#include <algorithm>
#include <cstdlib>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <opencv2/calib3d.hpp>
#include <opencv2/core.hpp>
#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

#include "audio/audio.hpp"
#include "config.hpp"
#include "errors.hpp"
#include "ai/policy.hpp"
#include "game/dataset.hpp"
#include "game/duel.hpp"
#include "game/game.hpp"
#include "game/leaderboard.hpp"
#include "game/mapCatalog.hpp"
#include "game/mapLoader.hpp"
#include "game/menu.hpp"
#include "game/session.hpp"
#include "net/duelLink.hpp"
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
    // Même code couleur que la scène AR OpenGL (config::CORNER_RGB, ici en BGR).
    const float* c = reva::config::CORNER_RGB[i % 4];
    const cv::Scalar color(255 * c[2], 255 * c[1], 255 * c[0]);
    cv::circle(img, r.predicted[i], 2, {255, 255, 255}, -1);  // position prédite (Kalman)
    cv::circle(img, r.corners[i], 6, color, 2, cv::LINE_AA);
    cv::putText(img, std::to_string(i), r.corners[i] + cv::Point2f(8, -8),
        cv::FONT_HERSHEY_SIMPLEX, 0.6, color, 2);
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

/// Cadences mesurées sur des fenêtres de 0,5 s, pour le panneau FPS (touche F).
struct FpsMeter {
  double windowStart = -1.0;
  long render = 0, vision = 0, mirror = 0, captureStart = 0;
  double procMsSum = 0.0, latencyMsSum = 0.0;
  std::vector<std::string> lines;

  // Appelé une fois par tour de boucle ; renvoie vrai quand les lignes sont recalculées.
  bool update(double now, long captured, bool headset) {
    if (windowStart < 0.0) { windowStart = now; captureStart = captured; return false; }
    const double dt = now - windowStart;
    if (dt < 0.5) return false;
    const double camFps = (captured - captureStart) / dt;
    lines = {cv::format("Rendu   %5.1f i/s", render / dt),
             cv::format("Vision  %5.1f i/s  %.1f ms", vision / dt,
                        vision ? procMsSum / vision : 0.0),
             cv::format("Camera  %5.1f i/s", camFps),
             cv::format("Latence %5.0f ms", vision ? latencyMsSum / vision : 0.0)};
    if (headset) lines.push_back(cv::format("Casque  %5.1f i/s", mirror / dt));
    windowStart = now;
    captureStart = captured;
    render = vision = mirror = 0;
    procMsSum = latencyMsSum = 0.0;
    return true;
  }
};

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

const char* modeName(const reva::RhythmGame& g) {
  return g.mode() == reva::RhythmGame::Position ? "Position (H : mode tap)"
                                                : "Tap + retour (H : mode position)";
}

/// Saisie du pseudo puis classement, à la fin d'une partie réussie.
struct ScoreScreen {
  enum State { Hidden, Typing, Shown };
  State state = Hidden;
  std::string pseudo;               ///< gardé pour la partie suivante
  std::vector<std::string> result;  ///< classement après la saisie

  void hide() {
    state = Hidden;
    result.clear();
    glSetTextInput(false);
  }

  std::vector<std::string> lines(const reva::RhythmGame& g, double now, bool headset) const {
    std::vector<std::string> out = {
        "TERMINE", cv::format("Score %d   Precision %.1f %%", g.score(), g.accuracy()),
        cv::format("Combo max %d   Miss %d", g.maxCombo(), g.count(reva::Miss)),
        cv::format("Decalage moyen %+.0f ms", g.meanErrorMs()), ""};
    if (state == Typing) {
      const bool blink = (long)(now * 2.0) % 2 == 0;
      out.push_back("Pseudo : " + pseudo + (blink ? "_" : " "));
      out.push_back("");
      out.push_back("Entree : enregistrer (vide : Anonyme)");
      out.push_back("Tab : ne pas enregistrer");
      if (headset) out.push_back("Manette : A/X enregistrer   B/Y ne pas enregistrer");
    } else {
      out.insert(out.end(), result.begin(), result.end());
      out.push_back("");
      out.push_back("R : rejouer   M : menu");
      out.push_back(modeName(g));
    }
    return out;
  }
};

std::vector<std::string> hudFor(const reva::GameSession& s, const reva::RhythmGame& g,
                                const reva::TrackResult& r, double now) {
  using S = reva::GameSession;
  switch (s.phase()) {
    case S::WaitSheet: return {"Montre la feuille a la camera", modeName(g)};
    case S::Calibrate:
      return {"Tiens la feuille immobile",
              cv::format("%d %%", (int)(100 * r.tilt.calibrationProgress()) / 10 * 10),
              modeName(g)};
    case S::Paused: return {"PAUSE", "Espace : reprendre", "M (ou bouton menu) : menu"};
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
              "R : rejouer   M : menu", modeName(g)};
  }
  return {};
}

}

/// Mode spectateur : pose d'une feuille virtuelle face à la caméra, à 450 mm, penchée de
/// rightDeg (bord droit qui s'éloigne) et upDeg (bord haut qui s'éloigne), dans la même
/// convention que TiltDetector (repère caméra : x droite, y bas, z devant).
void virtualSheetPose(double rightDeg, double upDeg, cv::Mat& rvec, cv::Mat& tvec) {
  const double d = CV_PI / 180.0;
  cv::Mat A, U;
  cv::Rodrigues(cv::Vec3d(0, -rightDeg * d, 0), A);
  cv::Rodrigues(cv::Vec3d(-upDeg * d, 0, 0), U);
  const cv::Mat facing = cv::Mat(cv::Matx<double,3,3>(1, 0, 0, 0, -1, 0, 0, 0, -1));
  cv::Rodrigues(cv::Mat(A * U * facing), rvec);
  tvec = cv::Mat(cv::Matx<double,3,1>(0.0, 0.0, 450.0));
}

void printUsage() {
  std::cout <<
      "Usage : CoursOpenCv [source] [camera.yaml] [map.json] [latence_ms] [options]\n"
      "  source      : camera (0, /dev/video9), image (input.jpg), video (input.mp4) ou URL\n"
      "  camera.yaml : calibration, ou 'auto' (camera du Quest)\n"
      "  map.json    : lance directement cette map ; absente ou '' : menu (Demarrer,\n"
      "                choix de la map de ../assets/maps, choix du mode). M : menu en jeu\n"
      "Options :\n"
      "  --enregistrer f.avi  enregistre la fenetre OpenGL des le lancement (touche E)\n"
      "  --fps                affiche les FPS des le lancement (touche F)\n"
      "  --ra / --sans-ra     force la scene AR de demonstration (cube, axes, coins ; touche C)\n"
      "  --miroir / --sans-miroir  force la vue miroir (par defaut : cameras locales seulement)\n"
      "  --vr                 mode VR : skybox en fond a la place de la camera (touche B)\n"
      "  --casque ip[:port]   envoie la pose et l'image du jeu a l'app Quest\n"
      "  --son-pc             garde le son sur le PC avec --casque\n"
      "  --avance-son ms      avance du son sur l'image au depart (defaut -300 ; F7/F8 : -/+10 ms ; le Quest 3S\n"
      "                       et le Quest 3 n'ont pas la meme latence audio)\n"
      "  --donnees dir        enregistre chaque partie (tilt, notes, score) pour l'IA\n"
      "  --ia-modele dir      l'IA joue a la place du tilt (dir : policy.bin + policy.json)\n"
      "  --duel 1|2           duel : cette instance est le joueur 1 ou 2 ; lancer l'autre\n"
      "                       instance avec l'autre numero (depart commun, scores echanges)\n"
      "  --duel-port n        port de base de la liaison locale du duel (47100)\n"
      "  --spectateur         avec --ia-modele : sans camera, feuille virtuelle penchee par\n"
      "                       l'IA sur fond VR. Seul argument : la map.\n"
      "  -h, --help           cette aide\n";
}

/**
 * Programme principal. Lève une reva::Error (SourceError, CalibrationError, MapError,
 * GraphicsError) en cas d'erreur fatale ; main() la transforme en message + code de sortie.
 */
int run(int argc, char* argv[]) {
  std::vector<std::string> args;
  std::string headsetAddr, recordPath, datasetDir, aiModelDir;
  bool keepPcSound = false, fpsAtStart = false, vrAtStart = false, spectator = false;
  int duelPlayer = 0, duelPort = 47100;
  double initialAvSyncMs = -300.0;  // Quest 3S (mesuré à l'oreille)
  int forceAr = -1, forceMirror = -1;  // -1 : automatique
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--casque" && i + 1 < argc) headsetAddr = argv[++i];
    else if (a == "--son-pc") keepPcSound = true;
    else if (a == "--avance-son" && i + 1 < argc) initialAvSyncMs = std::atof(argv[++i]);
    else if (a == "--enregistrer" && i + 1 < argc) recordPath = argv[++i];
    else if ((a == "--donnees" || a == "--dataset") && i + 1 < argc) datasetDir = argv[++i];
    else if (a == "--ia-modele" && i + 1 < argc) aiModelDir = argv[++i];
    else if (a == "--spectateur") spectator = true;
    else if (a == "--duel" && i + 1 < argc) duelPlayer = std::atoi(argv[++i]);
    else if (a == "--duel-port" && i + 1 < argc) duelPort = std::atoi(argv[++i]);
    else if (a == "--fps") fpsAtStart = true;
    else if (a == "--vr") vrAtStart = true;
    else if (a == "--ra") forceAr = 1;
    else if (a == "--sans-ra") forceAr = 0;
    else if (a == "--miroir") forceMirror = 1;
    else if (a == "--sans-miroir") forceMirror = 0;
    else if (a == "-h" || a == "--help") { printUsage(); return 0; }
    else if (a.size() > 2 && a.compare(0, 2, "--") == 0) {
      printUsage();
      throw reva::Error("Option inconnue : " + a);
    }
    else args.push_back(a);
  }
  namespace cfg = reva::config;
  if (duelPlayer != 0 && duelPlayer != 1 && duelPlayer != 2)
    throw reva::Error("--duel attend 1 ou 2");
  if (spectator && aiModelDir.empty())
    throw reva::Error("--spectateur demande --ia-modele");
  // Spectateur : ni source ni calibration, le seul argument est la map.
  if (spectator) args.insert(args.begin(), 2, std::string());
  auto arg = [&](size_t i, const char* def) {
    return i < args.size() && !args[i].empty() ? args[i] : std::string(def);
  };
  const std::string source = arg(0, cfg::DEFAULT_SOURCE);
  std::string camPath = arg(1, cfg::DEFAULT_CAMERA_YAML);
  // Map donnée en argument : partie directe (scripts, duel). Sinon : menu.
  const bool mapGiven = args.size() > 2 && !args[2].empty();
  std::string mapPath = mapGiven ? args[2] : std::string();
  // Retard caméra + filtre, soustrait à l'instant des taps d'inclinaison.
  double latency = std::atof(arg(3, cfg::DEFAULT_LATENCY_MS).c_str()) / 1000.0;

  if (!spectator && camPath == "auto") {
    // L'app Quest connaît les paramètres exacts de sa caméra : on les récupère.
    const bool http = source.rfind("http://", 0) == 0;
    const std::string base = http ? source.substr(0, source.find('/', 7)) : source;
    std::string yaml;
    if (!http || !reva::MjpegStream::httpGet(base + "/calib.yaml", yaml))
      throw reva::CalibrationError("Calibration auto impossible : " + base + "/calib.yaml");
    camPath = "../quest_camera.yaml";
    std::ofstream(camPath) << yaml;
    std::cout << "Calibration du casque enregistree dans " << camPath << std::endl;
  }

  std::unique_ptr<reva::HeadsetLink> headset;
  if (!headsetAddr.empty()) headset = std::make_unique<reva::HeadsetLink>(headsetAddr);

  reva::Beatmap beatmap;
  if (mapGiven && (!reva::loadMap(mapPath, beatmap) || beatmap.notes.empty()))
    throw reva::MapError("Impossible de charger la map " + mapPath);
  reva::Menu menu(reva::scanMaps(cfg::MAPS_DIR));
  reva::Leaderboard leaderboard(cfg::LEADERBOARD_PATH);
  menu.setScoreProvider([&](const std::string& chart) {
    leaderboard.reload();
    return leaderboard.lines(reva::Leaderboard::mapId(chart, cfg::MAPS_DIR), 10);
  });
  ScoreScreen scoreScreen;
  // Titre d'un chart dans le classement ; map hors du catalogue : son identifiant.
  auto chartTitle = [&](const std::string& id) {
    for (const reva::Menu::Chart& c : menu.charts())
      if (reva::Leaderboard::mapId(c.path, cfg::MAPS_DIR) == id) return c.title;
    return id;
  };
  bool inMenu = !mapGiven;
  bool playedFromMenu = false;  // M ramène alors au choix du mode de cette map

  // Vue miroir : seulement pour une caméra locale face au joueur. Une image ou une vidéo
  // s'affiche telle quelle. Caméra du casque (vue à la première personne) : pas de miroir,
  // et la pose envoyée au casque doit être celle de la vraie caméra.
  const bool firstPerson = headset || arg(1, "") == "auto";
  const bool mirrored = forceMirror >= 0
      ? forceMirror == 1
      : !firstPerson && reva::VisionProcessor::isCameraSource(source);
  std::unique_ptr<reva::VisionProcessor> vision;
  CameraParams cam;
  cv::Size frameSize(1280, 720);
  if (spectator) {
    // Caméra virtuelle sans distorsion (~65° de champ horizontal). Duel : fenêtre plus
    // petite pour que les deux tiennent côte à côte sur un écran 1920 px.
    if (duelPlayer) frameSize = cv::Size(940, 529);
    const double f = 1000.0 * frameSize.width / 1280.0;
    cam.K = cv::Mat(cv::Matx<double,3,3>(f, 0, frameSize.width / 2.0, 0, f, frameSize.height / 2.0,
             0, 0, 1));
    cam.dist = cv::Mat::zeros(1, 5, CV_64F);
  } else {
    vision = std::make_unique<reva::VisionProcessor>(source, camPath, mirrored);
    cam = vision->getCameraParams();
    frameSize = vision->getFrameSize();
  }
  if (!glCubeInit(cam, frameSize))
    throw reva::GraphicsError("Impossible d'initialiser OpenGL (GLFW/GLEW).");
  glSetMirror(headset != nullptr);
  if (duelPlayer) {
    glSetWindowTitle("Reva - duel, joueur " + std::to_string(duelPlayer));
    glSetWindowPos(10 + (duelPlayer - 1) * (frameSize.width + 20), 40);
  }
  if (!glRhythmInit()) {
    glCubeClose();
    throw reva::GraphicsError("Impossible de charger les textures du jeu (../assets).");
  }
  // Scène AR de démonstration : active par défaut sur une image ou une vidéo (validation
  // sur les données du sujet), désactivée en jeu devant une caméra.
  glCubeSetArScene(forceAr >= 0 ? forceAr == 1 : !spectator && !vision->isLive());
  // Le plan de référence du tilt (touche T) masquerait la scène AR : on le cache.
  if (glCubeArSceneEnabled() && glCubeTiltPlaneEnabled()) glCubeToggleTiltPlane();
  if (vrAtStart || spectator) glSetVrMode(true);  // spectateur : pas d'image caméra
  if (vision && vision->isStill()) std::cout << "Source : image fixe " << source << std::endl;
  if (!recordPath.empty() && !glStartRecording(recordPath))
    throw reva::Error("Impossible de creer la video " + recordPath);

  reva::RhythmGame game(beatmap.notes, beatmap.approach);
  reva::GameSession session(game);
  // Duel : liaison locale avec l'autre instance et départ commun.
  std::unique_ptr<reva::DuelLink> duel;
  reva::DuelSync duelSync(duelPlayer);
  reva::DuelState duelMe;
  double duelNextSend = 0.0;
  if (duelPlayer) {
    duel = std::make_unique<reva::DuelLink>(duelPlayer, duelPort);
    if (!duel->ok())
      throw reva::Error("Duel : port " + std::to_string(duelPort + duelPlayer - 1) +
                        " deja pris (une autre instance du joueur " +
                        std::to_string(duelPlayer) + " ?)");
    session.setGated(true);
    duelMe.player = duelPlayer;
    std::cout << "Duel : joueur " << duelPlayer << ", liaison locale sur le port "
              << duelPort + duelPlayer - 1 << ". Lance l'autre instance avec --duel "
              << (duelPlayer == 1 ? 2 : 1) << std::endl;
  }
  // IA (--ia-modele) : remplace le tilt du joueur ; le clavier reste actif.
  reva::TiltPolicy policy;
  reva::TiltDetector aiTilt;
  if (!aiModelDir.empty()) {
    std::string err;
    if (!policy.load(aiModelDir, &err)) throw reva::Error("Modele IA : " + err);
    std::cout << "IA : modele " << aiModelDir << " charge, elle joue a la place du tilt"
              << std::endl;
    if (!datasetDir.empty())
      std::cout << "Donnees : desactivees quand l'IA joue (on n'imite que les humains)"
                << std::endl;
  }
  // Collecte pour l'IA : une partie jouée = un dossier sous datasetDir.
  reva::DatasetRecorder recorder(policy.loaded() ? std::string() : datasetDir);
  if (recorder.enabled()) std::cout << "Donnees : " << datasetDir << std::endl;
  // Un redémarrage repasse par WaitSheet, mais la session peut revenir en Play dans la
  // même image (feuille toujours visible) : la partie en cours est close explicitement.
  auto endRecording = [&](const char* outcome) {
    recorder.writeEvents(game.takeNoteEvents());
    recorder.end(game, outcome, session.songTime(reva::monotonicSec()));
  };
  reva::GameSession::Phase prevPhase = session.phase();
  reva::AudioPlayer audio;
  // Duel : une seule musique sur le PC (celle du joueur 1) ; le joueur 2 l'entend dans son
  // casque ou pas du tout.
  if (duelPlayer == 2 && !headset) audio.setVolume(0.f);
  double audioOffset = 0.0;
  // Avance de la musique sur l'image, pour compenser le retard de la sortie son (F7/F8).
  double avSync = initialAvSyncMs / 1000.0;

  // Son dans le casque : la musique et les sons de frappe lui sont envoyés à chaque
  // connexion (et à chaque changement de map), puis il suit l'horloge du jeu. Sans
  // fichier audio (métronome), le son reste sur le PC.
  bool headsetMusic = false;
  const char* hitFiles[3] = {"../assets/hitsounds/drum-hitnormal.wav",
                             "../assets/hitsounds/drum-hitclap.wav",
                             "../assets/hitsounds/combobreak.mp3"};
  double lastClock = -1.0;
  bool pcMuted = false;
  auto sendHeadsetAudio = [&]() {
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
  };

  std::unique_ptr<reva::TrackingThread> tracking;
  if (vision) tracking = std::make_unique<reva::TrackingThread>(*vision);
  reva::TrackResult last;
  bool debug = false;
  bool showFps = fpsAtStart;
  FpsMeter fps;
  int seenHits = 0, seenMisses = 0;
  // Vue des notes : approche plus longue que celle de la map, les couloirs sont longs.
  double approach = 2.5;
  bool wideView = true;

  // Prépare une partie sur le chart choisi (argument ou menu). approachOverride > 0 :
  // approche imposée par le mode. Faux si le chart est illisible (on reste au menu).
  auto startMap = [&](const std::string& chart, double approachOverride) {
    reva::Beatmap loaded;
    if (!reva::loadMap(chart, loaded) || loaded.notes.empty()) {
      std::cerr << "Impossible de charger la map " << chart << std::endl;
      return false;
    }
    beatmap = std::move(loaded);
    mapPath = chart;
    game = reva::RhythmGame(beatmap.notes, beatmap.approach, menu.gameplay());
    session.restart();
    duelSync.reset();
    duelMe.total = (int)beatmap.notes.size() + (int)std::count_if(
        beatmap.notes.begin(), beatmap.notes.end(), [](const reva::Note& n) { return n.isHold(); });
    audioOffset = beatmap.audioOffset;
    if (beatmap.audio.empty() || !audio.loadMusic(beatmap.audio)) {
      audio.useMetronome(beatmap.bpm);
      audioOffset = 0.0;
    }
    headsetMusic = headset && !beatmap.audio.empty() && !readFile(beatmap.audio).empty();
    if (headsetMusic && headset->connected()) sendHeadsetAudio();
    if (!headsetMusic && pcMuted) {  // la map précédente jouait dans le casque
      audio.setVolume(1.f);
      pcMuted = false;
    }
    seenHits = seenMisses = 0;
    approach = approachOverride > 0.0 ? approachOverride : std::max(beatmap.approach, 2.5);
    std::cout << "Map : " << chart << " (" << modeName(game) << ")" << std::endl;
    return true;
  };
  if (mapGiven) startMap(mapPath, 0.0);
  else std::cout << "Menu : " << menu.maps().size() << " map(s) dans " << cfg::MAPS_DIR
                 << std::endl;

  while (true) {
    // 1) Commandes clavier
    if (glPollPassthroughToggle()) glCubeToggleBackground();
    if (glPollTiltPlaneToggle()) glCubeToggleTiltPlane();
    if (glPollFlatGameToggle()) {
      glCubeToggleFlatGame();
      std::cout << "Jeu " << (glCubeFlatGame() ? "en vue de dessus fixe" : "sur la feuille") << std::endl;
    }
    if (glPollPauseToggle() && !inMenu) session.togglePause(reva::monotonicSec());
    if (glPollKey(GLFW_KEY_N) && tracking) tracking->recalibrate();
    if (glPollKey(GLFW_KEY_X) && tracking) tracking->flipX();
    if (glPollKey(GLFW_KEY_Y) && tracking) tracking->flipY();
    const bool audioEarlier = glPollKey(GLFW_KEY_F8), audioLater = glPollKey(GLFW_KEY_F7);
    if (audioEarlier || audioLater) {
      avSync += audioEarlier ? 0.01 : -0.01;
      std::cout << "Avance du son : " << std::lround(avSync * 1000.0) << " ms" << std::endl;
    }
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
    if (glPollKey(GLFW_KEY_C)) {
      glCubeToggleArScene();
      std::cout << "Scene AR (cube, axes, coins) : "
                << (glCubeArSceneEnabled() ? "affichee" : "masquee") << std::endl;
    }
    if (glPollKey(GLFW_KEY_B) && glSetVrMode(!glVrMode())) {
      std::cout << "Mode VR : " << (glVrMode() ? "skybox" : "camera") << std::endl;
      if (headset) headset->sendReliable(glVrMode() ? "V 1\n" : "V 0\n");
    }
    if (glPollKey(GLFW_KEY_E)) {
      if (glIsRecording()) {
        glStopRecording();
      } else {
        static int index = 0;
        char name[64];
        std::snprintf(name, sizeof(name), "enregistrement_%03d.avi", index++);
        glStartRecording(name);
      }
    }
    if (glPollKey(GLFW_KEY_F)) {
      showFps = !showFps;
      if (!showFps) glSetInfo({});
    }
    if (glPollKey(GLFW_KEY_D)) {
      debug = !debug;
      if (!debug) cv::destroyAllWindows();
    }
    const bool keyEnter = glPollKey(GLFW_KEY_ENTER) | glPollKey(GLFW_KEY_KP_ENTER);
    const bool keyBack = glPollKey(GLFW_KEY_BACKSPACE);
    const bool keyTab = glPollKey(GLFW_KEY_TAB);
    // Manettes du casque (K) : toujours lues, pour ne pas les rejouer plus tard.
    const std::string pad = headset ? headset->takeButtons() : std::string();
    const bool keyMenu = glPollKey(GLFW_KEY_M) | (pad.find('M') != std::string::npos);
    const bool keyMode = glPollKey(GLFW_KEY_H);
    // Fin de partie : A/X de la manette rejoue (comme R), une fois le pseudo validé.
    const bool typing = scoreScreen.state == ScoreScreen::Typing;
    const bool overScreen = session.phase() == reva::GameSession::Finished ||
                            session.phase() == reva::GameSession::Failed;
    const bool keyReset = glRhythmPollReset() |
                          (overScreen && !typing && pad.find('E') != std::string::npos);
    if (typing) {
      reva::Leaderboard::type(scoreScreen.pseudo, glTakeText());
      const bool skip = keyTab || pad.find('B') != std::string::npos;
      const bool save = !skip && (keyEnter || pad.find('E') != std::string::npos);
      if (save || skip) {
        const std::string id = reva::Leaderboard::mapId(mapPath, cfg::MAPS_DIR);
        bool written = true;
        if (save) {
          reva::ScoreEntry e;
          e.map = id;
          e.title = chartTitle(id);
          e.pseudo = scoreScreen.pseudo;
          e.score = game.score();
          e.accuracy = game.accuracy();
          e.maxCombo = game.maxCombo();
          e.misses = game.count(reva::Miss);
          e.control = game.mode() == reva::RhythmGame::Position ? "Inclinaison" : "Tap";
          written = leaderboard.add(e);
        } else {
          leaderboard.reload();
        }
        scoreScreen.result = leaderboard.lines(id, 5, save ? scoreScreen.pseudo : "");
        if (!written) {
          scoreScreen.result.push_back("Ecriture impossible : ferme leaderboard.csv (Excel ?)");
          scoreScreen.result.push_back("Nouvel essai au prochain score ou en quittant");
        }
        scoreScreen.state = ScoreScreen::Shown;
        glSetTextInput(false);
      }
    }
    if (keyMenu && !inMenu) {
      // Retour au menu, sur le choix du mode de la map jouée.
      recorder.end(game, "interrupted", session.songTime(reva::monotonicSec()));
      session.restart();
      duelSync.reset();
      seenHits = seenMisses = 0;
      inMenu = true;
      if (playedFromMenu) menu.returnToModes();
    }
    if (keyMode && !inMenu) {
      game.setMode(game.mode() == reva::RhythmGame::Position ? reva::RhythmGame::Tap
                                                              : reva::RhythmGame::Position);
      menu.setGameplay(game.mode());  // l'option du menu suit
      std::cout << "Mode : " << modeName(game) << std::endl;
      endRecording("restarted");
      session.restart();
      duelSync.reset();
      seenHits = seenMisses = 0;
    }
    if (keyReset && !inMenu) {
      endRecording("restarted");
      session.restart();
      duelSync.reset();
      seenHits = seenMisses = 0;
    }

    // 2) Dernière image analysée (s'il y en a une nouvelle)
    reva::TrackResult fresh;
    if (!tracking) {
      // Spectateur : feuille toujours vue, penchée comme le tilt de l'IA (image précédente).
      last.time = reva::monotonicSec();
      ++last.frameId;
      last.found = true;
      last.tilt = aiTilt;
      virtualSheetPose(aiTilt.angleRight(), aiTilt.angleUp(), last.rvec, last.tvec);
      if (!inMenu) session.onTracking(true, true, last.time);
      if (headset) headset->sendPose(last.frameId, true, last.rvec, last.tvec);
    } else if (tracking->poll(fresh)) {
      last = std::move(fresh);
      ++fps.vision;
      fps.procMsSum += last.procMs;
      fps.latencyMsSum += (reva::monotonicSec() - last.time) * 1000.0;  // capture -> rendu
      glCubeSetBackground(last.frame);
      if (!inMenu) session.onTracking(last.found, last.tilt.calibrated(), last.time);
      if (headset) headset->sendPose(last.frameId, last.found, last.rvec, last.tvec);
      if (std::getenv("REVA_POSE_DEBUG")) {
        static int n = 0;
        if (n++ % 15 == 0)
          std::cout << "[pose] image " << last.frameId << (last.found ? " trouvee" : " absente")
                    << " age " << (int)((reva::monotonicSec() - last.time) * 1000) << " ms"
                    << std::endl;
      }
      if (debug) showDebug(last, cam);
    } else if (tracking->ended()) {
      break;
    }
    if (debug) cv::waitKey(1);

    // 3) Menu, ou jeu. Les taps d'abord : ils sont datés, donc toujours jugés avant les Miss.
    const double now = reva::monotonicSec();
    session.setLatency(latency);
    using Session = reva::GameSession;
    if (inMenu) {
      // Flèches (haut/bas choisir, droite valider, gauche retour), Entrée / Retour arrière
      // et manettes du casque. Pas d'inclinaison : la feuille peut être mal détectée.
      std::vector<int> moves;
      int keyDir;
      bool keyPress;
      while (glRhythmPollTap(&keyDir, &keyPress))
        if (keyPress) moves.push_back(keyDir);
      if (tracking) tracking->takeTaps();  // ignorés, mais vidés pour ne pas s'accumuler
      for (char c : pad) {  // manette : stick haut/bas, A/X valider, B/Y retour
        if (c == 'U') moves.push_back(0);
        else if (c == 'D') moves.push_back(1);
        else if (c == 'L' || c == 'B') moves.push_back(2);
        else if (c == 'R' || c == 'E') moves.push_back(3);
      }
      if (keyEnter) moves.push_back(3);
      if (keyBack) moves.push_back(2);
      reva::Menu::Action action = reva::Menu::None;
      for (int m : moves) {
        if (m == 0) menu.up();
        else if (m == 1) menu.down();
        else if (m == 2) menu.back();
        else action = menu.confirm();
        if (action != reva::Menu::None) break;
      }
      if (action == reva::Menu::Quit) break;
      if (action == reva::Menu::Play) {
        const reva::MapMode& mode = *menu.selectedMode();
        if (startMap(mode.chart, mode.approach)) {
          inMenu = false;
          playedFromMenu = true;
        }
      }
      if (duel) duel->poll(now);
    } else {
    for (const reva::TapEvent& t : tracking ? tracking->takeTaps() : std::vector<reva::TapEvent>()) {
      if (policy.loaded()) continue;  // l'IA remplace le tilt humain
      if (t.press) session.tap(t.dir, t.time, latency, Session::Tilt);
      else session.release(t.dir, t.time, latency, Session::Tilt);
    }
    if (policy.loaded()) {
      // Pas de latence : l'IA voit le temps musical exact. Hors jeu : neutre (relâche).
      double aiRight = 0.0, aiUp = 0.0;
      if (session.phase() == Session::Play) {
        policy.observe(game.notes(), session.songTime(now));
        policy.act(aiRight, aiUp);
      }
      aiTilt.feed(aiRight, aiUp, now);
      for (const reva::TapEvent& t : aiTilt.takeTaps()) {
        if (t.press) session.tap(t.dir, t.time, 0.0, Session::Ai);
        else session.release(t.dir, t.time, 0.0, Session::Ai);
      }
      if (std::getenv("REVA_IA_DEBUG")) {
        static int n = 0;
        if (n++ % 30 == 0)
          std::cout << "[ia] t=" << session.songTime(now) << " droite=" << aiRight
                    << " haut=" << aiUp << " dir=" << aiTilt.activeDir() << std::endl;
      }
    }
    int dir;
    bool press;
    while (glRhythmPollTap(&dir, &press)) {
      if (press) session.tap(dir, now, 0.0, Session::Keyboard);
      else session.release(dir, now, 0.0, Session::Keyboard);
    }
    // Duel : état de l'adversaire, départ commun (avant session.update qui le consomme).
    if (duel) {
      duel->poll(now);
      const double startAt = duelSync.update(session.waitingAtGate(),
                                             duel->hasPeer() ? &duel->peer() : nullptr, now);
      if (startAt >= 0.0) session.setStartAt(startAt);
    }
    session.update(now);

    // 3b) Collecte pour l'IA : démarre à l'entrée en jeu, se termine à la fin/échec.
    {
      const Session::Phase phase = session.phase();
      if (phase == Session::Play && !recorder.recording())
        recorder.begin(beatmap, mapPath, game, (int)std::lround(latency * 1000.0));
      // Toujours vider la file, même sans collecte, pour ne pas l'accumuler.
      recorder.writeEvents(game.takeNoteEvents());
      if (recorder.recording()) {
        reva::FrameSample sample;
        sample.now = now;
        sample.songTime = session.songTime(now);
        sample.phase = static_cast<int>(phase);
        sample.frameId = last.frameId;
        sample.captureTime = last.time;
        sample.found = last.found;
        sample.calibrated = last.tilt.calibrated();
        sample.tiltRight = last.tilt.angleRight();
        sample.tiltUp = last.tilt.angleUp();
        sample.tiltMagnitude = last.tilt.magnitude();
        sample.tiltAngle = last.tilt.angleDeg();
        sample.activeDir = last.tilt.activeDir();
        recorder.writeFrame(sample, game);
      }
      if (phase == Session::Finished || phase == Session::Failed) {
        recorder.end(game, phase == Session::Failed ? "failed" : "finished",
                     session.songTime(now));
      } else if (recorder.recording() && phase == Session::WaitSheet &&
                 prevPhase != Session::WaitSheet) {
        recorder.end(game, "interrupted", session.songTime(now));
      }
      prevPhase = phase;
    }
    }  // fin du jeu (hors menu)

    // 3c) Classement : pseudo demandé à la fin d'une partie réussie (jamais pour l'IA).
    if (session.phase() != Session::Finished) {
      if (scoreScreen.state != ScoreScreen::Hidden) scoreScreen.hide();
    } else if (scoreScreen.state == ScoreScreen::Hidden && !policy.loaded()) {
      scoreScreen.state = ScoreScreen::Typing;
      glSetTextInput(true);
    }

    // 4) Son
    audio.sync(session.songTime(now) + audioOffset + avSync,
               !inMenu && session.phase() == reva::GameSession::Play &&
               session.clock().running(now));
    const int strong = game.count(reva::Perfect) + game.count(reva::Great);
    const int hits = strong + game.count(reva::Good) + game.count(reva::Bad);
    const bool strongHit = game.lastJudgement() <= reva::Great;
    if (hits > seenHits) audio.playHit(strongHit);
    if (game.count(reva::Miss) > seenMisses) audio.playMiss();
    // À chaque connexion du casque : mode VR, puis musique et sons de frappe.
    const bool headsetJoined = headset && headset->takeConnected();
    if (headsetJoined) headset->sendReliable(glVrMode() ? "V 1\n" : "V 0\n");
    if (headsetMusic) {
      if (headsetJoined) sendHeadsetAudio();
      if (hits > seenHits) headset->sendReliable(strongHit ? "S 1\n" : "S 0\n");
      if (game.count(reva::Miss) > seenMisses) headset->sendReliable("S 2\n");
      if (now - lastClock >= 0.05) {
        lastClock = now;
        headset->sendClock(session.songTime(now) + avSync,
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
    if (headset && glPollMirrorFrame(mirror)) {
      headset->sendMirror(mirror.rgba, mirror.regionW, mirror.regionH);
      ++fps.mirror;
    }

    // 6) Panneau FPS (touche F) : fenêtre et image du casque.
    ++fps.render;
    fps.update(now, tracking ? tracking->capturedFrames() : 0, headset != nullptr);

    // 6b) Duel : annonce notre état (30 Hz), panneau adversaire (fenêtre et casque).
    reva::DuelState peerState;
    peerState.player = duelPlayer == 1 ? 2 : 1;
    bool peerAlive = false;
    if (duel) {
      if (duel->hasPeer()) peerState = duel->peer();
      peerAlive = duel->peerAlive(now);
      const Session::Phase ph = session.phase();
      duelMe.ready = !inMenu && session.waitingAtGate();
      duelMe.startAt = duelPlayer == 1 ? duelSync.startAt() : -1.0;
      duelMe.score = game.score();
      duelMe.combo = game.combo();
      duelMe.hp = game.hp();
      duelMe.judged = game.judgedCount();
      duelMe.finished = ph == Session::Finished;
      duelMe.failed = ph == Session::Failed;
      if (now >= duelNextSend) {
        duel->send(duelMe);
        duelNextSend = now + 1.0 / 30.0;
      }
    }
    std::vector<std::string> info;
    if (duel) info = reva::duelInfoLines(duelMe, peerState, peerAlive);
    if (showFps) info.insert(info.end(), fps.lines.begin(), fps.lines.end());
    glSetInfo(info);

    // 7) Rendu (et image miroir pour le casque, relue à la prochaine boucle)
    glRhythmSetView(approach, wideView);
    // Flèche centrale et directions appuyées : celles de l'IA quand elle joue.
    glCubeSetGame(inMenu ? nullptr : &game, policy.loaded() ? &aiTilt : &last.tilt, last.sheet,
                  session.songTime(now));
    std::vector<std::string> hud =
        inMenu ? menu.lines()
        : scoreScreen.state != ScoreScreen::Hidden
            ? scoreScreen.lines(game, now, headset && headset->connected())
            : hudFor(session, game, last, now);
    if (inMenu && headset && headset->connected())
      hud.push_back("Manette : stick choisir   A/X valider   B/Y retour");
    if (duel && !inMenu) {
      const Session::Phase ph = session.phase();
      const bool waiting = session.waitingAtGate();
      const std::vector<std::string> extra = reva::duelHudLines(
          waiting, duelSync.startAt() >= 0.0 ? duelSync.startAt() - now : -1.0, peerAlive,
          ph == Session::Finished || ph == Session::Failed, reva::duelResult(duelMe, peerState),
          duelMe, peerState);
      if (waiting) hud = extra;
      else hud.insert(hud.begin(), extra.begin(), extra.end());
    }
    glSetHud(hud);
    if (!glCubeDraw(last.found, last.rvec, last.tvec)) break;
  }

  recorder.end(game, "interrupted", session.songTime(reva::monotonicSec()));
  glCubeClose();
  return 0;
}

int main(int argc, char* argv[]) {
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
