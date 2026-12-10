#include "game/duel.hpp"

#include <cstdio>
#include <cstdlib>

namespace reva {

  std::string encodeDuel(const DuelState& s) {
    char buf[192];
    std::snprintf(buf, sizeof(buf), "REVADUEL 1 %d %d %.6f %d %d %d %d %d %d %d", s.player,
                  s.ready ? 1 : 0, s.startAt, s.score, s.combo, s.hp, s.judged, s.total,
                  s.finished ? 1 : 0, s.failed ? 1 : 0);
    return buf;
  }

  bool decodeDuel(const std::string& line, DuelState& out) {
    int version = 0, player = 0, ready = 0, finished = 0, failed = 0;
    DuelState s;
    const int n = std::sscanf(line.c_str(), "REVADUEL %d %d %d %lf %d %d %d %d %d %d %d", &version,
                              &player, &ready, &s.startAt, &s.score, &s.combo, &s.hp, &s.judged,
                              &s.total, &finished, &failed);
    if (n != 11 || version != 1 || (player != 1 && player != 2)) return false;
    s.player = player;
    s.ready = ready != 0;
    s.finished = finished != 0;
    s.failed = failed != 0;
    out = s;
    return true;
  }

  double DuelSync::update(bool localReady, const DuelState* peer, double now) {
    if (!localReady) {
      reset();  // pas (ou plus) au portillon : on renégocie au prochain passage
      return -1.0;
    }
    if (startAt_ >= 0.0) return startAt_;
    if (!peer) return -1.0;
    if (player_ == 1) {
      if (peer->ready) startAt_ = now + countdown;
    } else if (peer->startAt > now) {
      startAt_ = peer->startAt;  // une date passée est celle d'une partie précédente
    }
    return startAt_;
  }

  DuelResult duelResult(const DuelState& me, const DuelState& other) {
    if (!me.over() || !other.over()) return DuelResult::Pending;
    if (me.failed != other.failed) return me.failed ? DuelResult::Loss : DuelResult::Win;
    if (me.score == other.score) return DuelResult::Draw;
    return me.score > other.score ? DuelResult::Win : DuelResult::Loss;
  }

  std::vector<std::string> duelInfoLines(const DuelState& me, const DuelState& peer,
                                         bool peerAlive) {
    char buf[64];
    std::vector<std::string> lines;
    std::snprintf(buf, sizeof(buf), "Adversaire J%d", peer.player);
    lines.push_back(peerAlive ? buf : std::string(buf) + " (hors ligne)");
    if (!peerAlive) return lines;
    std::snprintf(buf, sizeof(buf), "Score %d (%+d)", peer.score, peer.score - me.score);
    lines.push_back(buf);
    std::snprintf(buf, sizeof(buf), "Combo %d  PV %d", peer.combo, peer.hp);
    lines.push_back(buf);
    if (peer.failed) lines.push_back("ECHEC");
    else if (peer.finished) lines.push_back("TERMINE");
    return lines;
  }

  std::vector<std::string> duelHudLines(bool waitingForStart, double startIn, bool peerAlive,
                                        bool meOver, DuelResult result, const DuelState& me,
                                        const DuelState& peer) {
    char buf[96];
    if (waitingForStart) {
      if (startIn >= 0.0) {
        std::snprintf(buf, sizeof(buf), "Depart dans %d", (int)startIn + 1);
        return {buf};
      }
      return {peerAlive ? "En attente de l'adversaire" : "Lance l'autre instance du duel"};
    }
    if (!meOver) return {};
    if (result == DuelResult::Pending)
      return {"Termine", "En attente de l'adversaire"};
    std::snprintf(buf, sizeof(buf), "Toi %d   Adversaire %d", me.score, peer.score);
    return {result == DuelResult::Win ? "VICTOIRE" : result == DuelResult::Loss ? "DEFAITE"
                                                                                   : "EGALITE",
            buf};
  }

}
