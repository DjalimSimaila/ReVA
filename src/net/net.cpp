#include "net/net.hpp"

#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <arpa/inet.h>
  #include <fcntl.h>
  #include <netdb.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <unistd.h>
#endif

namespace reva::net {

#ifdef _WIN32
  const socket_t BAD_SOCKET = (socket_t)INVALID_SOCKET;

  namespace {
    struct WinsockInit {
      WinsockInit() { WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa); }
      ~WinsockInit() { WSACleanup(); }
    };
    void ensureInit() { static WinsockInit init; }
    void setTimeout(socket_t s, int opt, int ms) {
      DWORD t = (DWORD)ms;
      setsockopt((SOCKET)s, SOL_SOCKET, opt, (const char*)&t, sizeof(t));
    }
  }
#else
  const socket_t BAD_SOCKET = -1;

  namespace {
    void ensureInit() {}
    void setTimeout(socket_t s, int opt, int ms) {
      timeval t{ms / 1000, (ms % 1000) * 1000};
      setsockopt(s, SOL_SOCKET, opt, &t, sizeof(t));
    }
  }
#endif

  socket_t connectTo(const std::string& host, int port, int sendTimeoutMs, int recvTimeoutMs) {
    ensureInit();
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0)
      return BAD_SOCKET;

    socket_t s = (socket_t)socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s != BAD_SOCKET && connect(s, res->ai_addr, (int)res->ai_addrlen) != 0) {
      closeSocket(s);
      s = BAD_SOCKET;
    }
    freeaddrinfo(res);
    if (s == BAD_SOCKET) return s;

    int one = 1;  // pas d'algorithme de Nagle : chaque message part tout de suite
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));
    if (sendTimeoutMs > 0) setTimeout(s, SO_SNDTIMEO, sendTimeoutMs);
    if (recvTimeoutMs > 0) setTimeout(s, SO_RCVTIMEO, recvTimeoutMs);
    return s;
  }

  void closeSocket(socket_t s) {
#ifdef _WIN32
    closesocket((SOCKET)s);
#else
    close(s);
#endif
  }

  bool sendAll(socket_t s, const void* data, size_t len) {
    auto p = (const char*)data;
    while (len > 0) {
      int n = ::send(s, p, (int)len, 0);
      if (n <= 0) return false;
      p += n;
      len -= (size_t)n;
    }
    return true;
  }

  int recvSome(socket_t s, void* buf, size_t len) {
    return (int)::recv(s, (char*)buf, (int)len, 0);
  }

  int recvReady(socket_t s, void* buf, size_t len) {
    fd_set set;
    FD_ZERO(&set);
#ifdef _WIN32
    FD_SET((SOCKET)s, &set);
#else
    FD_SET(s, &set);
#endif
    timeval zero{0, 0};
    const int r = ::select((int)s + 1, &set, nullptr, nullptr, &zero);
    if (r < 0) return -1;
    if (r == 0) return -2;  // rien à lire
    return recvSome(s, buf, len);
  }

  socket_t udpBindLocal(int port) {
    ensureInit();
    socket_t s = (socket_t)socket(AF_INET, SOCK_DGRAM, 0);
    if (s == BAD_SOCKET) return s;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (const sockaddr*)&addr, sizeof(addr)) != 0) {
      closeSocket(s);
      return BAD_SOCKET;
    }
#ifdef _WIN32
    u_long nonBlocking = 1;
    ioctlsocket((SOCKET)s, FIONBIO, &nonBlocking);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
    return s;
  }

  bool udpSendLocal(socket_t s, int port, const void* data, size_t len) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return ::sendto(s, (const char*)data, (int)len, 0, (const sockaddr*)&addr, sizeof(addr)) ==
           (int)len;
  }

  int udpRecv(socket_t s, void* buf, size_t len) {
    const int n = (int)::recvfrom(s, (char*)buf, (int)len, 0, nullptr, nullptr);
    return n > 0 ? n : 0;
  }

  bool parseHttpUrl(const std::string& url, std::string& host, int& port, std::string& path) {
    const std::string prefix = "http://";
    if (url.rfind(prefix, 0) != 0) return false;
    std::string rest = url.substr(prefix.size());
    auto slash = rest.find('/');
    std::string hostPort = rest.substr(0, slash);
    path = slash == std::string::npos ? "/" : rest.substr(slash);
    auto colon = hostPort.rfind(':');
    host = hostPort.substr(0, colon);
    port = colon == std::string::npos ? 80 : std::stoi(hostPort.substr(colon + 1));
    return !host.empty();
  }

}
