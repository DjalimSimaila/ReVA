// Fait jouer l'IA sur une map sans caméra ni rendu, avec la logique exacte du jeu
// (RhythmGame + GameSession + TiltDetector::feed), plus vite que le temps réel.
//
//   ./reva_sim modele/ ../assets/maps/digital-scream/map.json [position|tap] [fps]
//
// Affiche score, précision, jugements, erreur de timing et holds, comparables aux
// parties humaines (tools/dataset.py stats).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "ai/policy.hpp"
#include "game/mapLoader.hpp"
#include "game/session.hpp"
#include "pose/tilt.hpp"

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "Usage : reva_sim modele/ map.json [position|tap] [fps=60]\n");
    return 2;
  }
  reva::TiltPolicy policy;
  std::string err;
  if (!policy.load(argv[1], &err)) {
    std::fprintf(stderr, "Modele IA : %s\n", err.c_str());
    return 1;
  }
  reva::Beatmap map;
  if (!reva::loadMap(argv[2], map) || map.notes.empty()) {
    std::fprintf(stderr, "Map illisible : %s\n", argv[2]);
    return 1;
  }
  const bool tap = argc > 3 && std::string(argv[3]) == "tap";
  const double fps = argc > 4 ? std::atof(argv[4]) : 60.0;

  using S = reva::GameSession;
  reva::RhythmGame game(map.notes, map.approach,
                        tap ? reva::RhythmGame::Tap : reva::RhythmGame::Position);
  S session(game);
  reva::TiltDetector tilt;
  int holdHeads = 0, holdTails = 0, tailsOk = 0;
  for (const reva::Note& n : map.notes) holdHeads += n.isHold();

  double now = 0.0;
  const double limit = map.notes.back().endTime + map.notes.back().hitTime + 30.0;
  double errSum = 0.0, errSq = 0.0;
  int errN = 0;
  while (session.phase() != S::Finished && session.phase() != S::Failed && now < limit) {
    now += 1.0 / fps;
    session.onTracking(true, true, now);
    double right = 0.0, up = 0.0;
    if (session.phase() == S::Play) {
      policy.observe(game.notes(), session.songTime(now));
      policy.act(right, up);
    }
    tilt.feed(right, up, now);
    for (const reva::TapEvent& t : tilt.takeTaps()) {
      if (t.press) session.tap(t.dir, t.time, 0.0, S::Ai);
      else session.release(t.dir, t.time, 0.0, S::Ai);
    }
    session.update(now);
    for (const reva::NoteEvent& e : game.takeNoteEvents()) {
      if (e.judgement == reva::Miss && std::getenv("REVA_SIM_MISS")) {
        const reva::Note& n = map.notes[e.note];
        const double prevEnd = e.note ? std::max(map.notes[e.note - 1].hitTime, map.notes[e.note - 1].endTime) : -1;
        std::printf("  Miss note %d a %.2f s dir %d %s%s ecart avec la precedente %.2f s\n", e.note,
                    n.hitTime, n.dir, n.isHold() ? "HOLD " : "", e.tail ? "(queue)" : "",
                    n.hitTime - prevEnd);
      }
      if (e.tail) {
        ++holdTails;
        tailsOk += e.judgement != reva::Miss;
      } else if (e.judgement != reva::Miss) {
        errSum += e.error * 1000.0;
        errSq += e.error * e.error * 1e6;
        ++errN;
      }
    }
  }

  const double mean = errN ? errSum / errN : 0.0;
  const double sd = errN ? std::sqrt(std::max(0.0, errSq / errN - mean * mean)) : 0.0;
  std::printf("map %s, mode %s, %d notes (%d holds)\n", argv[2], tap ? "tap" : "position",
              (int)map.notes.size(), holdHeads);
  std::printf("issue      : %s a %.1f s\n",
              session.phase() == S::Finished ? "terminee" :
              session.phase() == S::Failed ? "echec (PV a 0)" : "temps limite",
              session.songTime(now));
  std::printf("score      : %d   precision %.1f %%   combo max %d   PV %d\n", game.score(),
              game.accuracy(), game.maxCombo(), game.hp());
  std::printf("jugements  : Perfect %d  Great %d  Good %d  Bad %d  Miss %d\n",
              game.count(reva::Perfect), game.count(reva::Great), game.count(reva::Good),
              game.count(reva::Bad), game.count(reva::Miss));
  std::printf("timing     : %+.1f +/- %.1f ms   holds tenus %d/%d\n", mean, sd, tailsOk,
              holdTails);
  return 0;
}
