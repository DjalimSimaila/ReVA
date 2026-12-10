/**
 * @file duel.hpp
 * @brief Mode duel : état échangé entre deux instances du jeu, départ commun, résultat.
 *
 * Chaque joueur fait tourner sa propre instance (sa fenêtre, sa caméra ou son IA, son
 * casque, sa calibration, son score). Les instances s'échangent seulement un petit état
 * (voir DuelState) sur 127.0.0.1. Ce fichier est de la logique pure, sans socket
 * (net/duelLink.hpp) ni OpenGL.
 */
#ifndef DUEL_HPP
#define DUEL_HPP

#include <string>
#include <vector>

namespace reva {

  /// Ce qu'un joueur annonce à l'autre (une ligne de texte par datagramme).
  struct DuelState {
    int player = 0;           ///< 1 (hôte, fixe le départ) ou 2
    bool ready = false;       ///< calibré, attend le départ commun
    double startAt = -1.0;    ///< départ commun (horloge monotone, s), -1 : pas encore fixé
    int score = 0, combo = 0, hp = 100;
    int judged = 0, total = 0;     ///< notes jugées / notes de la map
    bool finished = false;    ///< map terminée
    bool failed = false;      ///< PV à zéro

    bool over() const { return finished || failed; }
  };

  std::string encodeDuel(const DuelState& s);
  bool decodeDuel(const std::string& line, DuelState& out);

  /// Négociation du départ. L'hôte (joueur 1) fixe la date quand les deux sont prêts ;
  /// l'autre l'adopte. À appeler à chaque image.
  class DuelSync {
    public:
      static constexpr double countdown = 3.0;  ///< délai entre « les deux prêts » et le départ

      explicit DuelSync(int player) : player_(player) {}

      /// localReady : calibré et en attente du départ. peer : dernier état reçu (ou nullptr).
      /// Retourne la date de départ dès qu'elle est connue, sinon -1.
      double update(bool localReady, const DuelState* peer, double now);

      double startAt() const { return startAt_; }  ///< fixée par nous (hôte) ou adoptée
      void reset() { startAt_ = -1.0; applied_ = false; }

    private:
      int player_;
      double startAt_ = -1.0;
      bool applied_ = false;
  };

  enum class DuelResult { Pending, Win, Loss, Draw };

  /// Résultat quand les deux ont fini : celui qui n'a pas échoué gagne, sinon le meilleur
  /// score. Pending tant que l'un des deux joue encore.
  DuelResult duelResult(const DuelState& me, const DuelState& other);

  /// Panneau d'info (ASCII) sur l'adversaire, vide si aucune nouvelle depuis 2 s.
  std::vector<std::string> duelInfoLines(const DuelState& me, const DuelState& peer, bool peerAlive);

  /// Lignes centrales du HUD pendant l'attente du départ et à la fin ; vide sinon.
  std::vector<std::string> duelHudLines(bool waitingForStart, double startIn, bool peerAlive,
                                        bool meOver, DuelResult result, const DuelState& me,
                                        const DuelState& peer);

}

#endif // DUEL_HPP
