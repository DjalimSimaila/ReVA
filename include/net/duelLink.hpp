/**
 * @file duelLink.hpp
 * @brief Liaison UDP locale entre les deux instances d'un duel (127.0.0.1).
 */
#ifndef DUEL_LINK_HPP
#define DUEL_LINK_HPP

#include "game/duel.hpp"
#include "net/net.hpp"

namespace reva {

  /// Le joueur N écoute sur basePort + N - 1 et écrit à l'autre. Aucune connexion :
  /// chaque datagramme est un état complet, les pertes ne gênent donc pas.
  class DuelLink {
    public:
      DuelLink(int player, int basePort);
      ~DuelLink();
      DuelLink(const DuelLink&) = delete;
      DuelLink& operator=(const DuelLink&) = delete;

      bool ok() const { return socket_ != net::BAD_SOCKET; }
      int player() const { return player_; }

      void send(const DuelState& state);
      /// Vide la file ; vrai si un nouvel état de l'adversaire est arrivé.
      bool poll(double now);

      bool hasPeer() const { return heard_ >= 0.0; }
      const DuelState& peer() const { return peer_; }
      /// Adversaire vu dans les 2 dernières secondes.
      bool peerAlive(double now) const { return heard_ >= 0.0 && now - heard_ < 2.0; }

    private:
      int player_, port_, peerPort_;
      net::socket_t socket_;
      DuelState peer_;
      double heard_ = -1.0;
  };

}

#endif // DUEL_LINK_HPP
