/**
 * @file net.hpp
 * @brief Sockets TCP minimales, portables Windows / POSIX.
 */
#ifndef REVA_NET_HPP
#define REVA_NET_HPP

/// Petites fonctions réseau TCP communes (Windows / Linux).

#include <cstddef>
#include <string>

namespace reva::net {

#ifdef _WIN32
  using socket_t = unsigned long long;  ///< SOCKET
#else
  using socket_t = int;
#endif
  extern const socket_t BAD_SOCKET;

  /// Ouvre une connexion TCP (TCP_NODELAY, timeouts en ms ; 0 = pas de timeout).
  socket_t connectTo(const std::string& host, int port, int sendTimeoutMs = 2000, int recvTimeoutMs = 0);
  void closeSocket(socket_t s);
  bool sendAll(socket_t s, const void* data, size_t len);
  /// Nombre d'octets lus (0 = connexion fermée, <0 = erreur)
  int recvSome(socket_t s, void* buf, size_t len);
  /// Comme recvSome, sans attendre : -2 s'il n'y a rien à lire pour l'instant.
  int recvReady(socket_t s, void* buf, size_t len);

  /// UDP local (mode duel) : socket non bloquant lié à 127.0.0.1:port. BAD_SOCKET si le
  /// port est pris.
  socket_t udpBindLocal(int port);
  /// Envoie un datagramme à 127.0.0.1:port.
  bool udpSendLocal(socket_t s, int port, const void* data, size_t len);
  /// Lit un datagramme s'il y en a un : nombre d'octets, 0 si rien à lire.
  int udpRecv(socket_t s, void* buf, size_t len);

  /// Découpe "http://host:port/chemin" (port 80 par défaut)
  bool parseHttpUrl(const std::string& url, std::string& host, int& port, std::string& path);

}

#endif
