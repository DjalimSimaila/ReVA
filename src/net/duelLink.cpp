#include "net/duelLink.hpp"

#include <string>

namespace reva {

  DuelLink::DuelLink(int player, int basePort)
      : player_(player), port_(basePort + player - 1), peerPort_(basePort + (player == 1 ? 1 : 0)),
        socket_(net::udpBindLocal(port_)) {}

  DuelLink::~DuelLink() {
    if (ok()) net::closeSocket(socket_);
  }

  void DuelLink::send(const DuelState& state) {
    if (!ok()) return;
    const std::string line = encodeDuel(state);
    net::udpSendLocal(socket_, peerPort_, line.data(), line.size());
  }

  bool DuelLink::poll(double now) {
    if (!ok()) return false;
    bool got = false;
    char buf[256];
    while (const int n = net::udpRecv(socket_, buf, sizeof(buf) - 1)) {
      buf[n] = 0;
      DuelState s;
      if (!decodeDuel(buf, s) || s.player == player_) continue;  // pas de nous-mêmes
      peer_ = s;
      heard_ = now;
      got = true;
    }
    return got;
  }

}
