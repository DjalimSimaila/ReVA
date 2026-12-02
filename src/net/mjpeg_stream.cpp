#include "net/mjpeg_stream.hpp"
#include "net/net.hpp"

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <memory>
#include <iostream>

namespace reva {

  namespace {

    // Lecture bufferisée d'une socket : lignes HTTP et blocs de taille connue
    class Reader {
      public:
        explicit Reader(net::socket_t s) : sock(s) {}

        bool readLine(std::string& line) {
          line.clear();
          while (true) {
            auto nl = std::find(buf.begin() + pos, buf.begin() + end, '\n');
            if (nl != buf.begin() + end) {
              line.append(buf.begin() + pos, nl);
              pos = (size_t)(nl - buf.begin()) + 1;
              if (!line.empty() && line.back() == '\r') line.pop_back();
              return true;
            }
            line.append(buf.begin() + pos, buf.begin() + end);
            pos = end = 0;
            if (line.size() > 8192 || !fill()) return false;
          }
        }

        bool readExact(unsigned char* out, size_t n) {
          while (n > 0) {
            if (pos == end) {
              pos = end = 0;
              if (!fill()) return false;
            }
            size_t k = std::min(n, end - pos);
            std::memcpy(out, buf.data() + pos, k);
            pos += k; out += k; n -= k;
          }
          return true;
        }

      private:
        bool fill() {
          int n = net::recvSome(sock, buf.data() + end, buf.size() - end);
          if (n <= 0) return false;
          end += (size_t)n;
          return true;
        }

        net::socket_t sock;
        std::vector<char> buf = std::vector<char>(64 * 1024);
        size_t pos = 0, end = 0;
    };

    bool startsWithNoCase(const std::string& s, const char* prefix) {
      size_t n = std::strlen(prefix);
      if (s.size() < n) return false;
      for (size_t i = 0; i < n; ++i)
        if (std::tolower((unsigned char)s[i]) != std::tolower((unsigned char)prefix[i])) return false;
      return true;
    }

    std::string headerValue(const std::string& line) {
      auto colon = line.find(':');
      if (colon == std::string::npos) return "";
      size_t start = line.find_first_not_of(' ', colon + 1);
      return start == std::string::npos ? "" : line.substr(start);
    }

    net::socket_t httpRequest(const std::string& host, int port, const std::string& path,
                              int recvTimeoutMs, std::unique_ptr<Reader>& reader) {
      net::socket_t s = net::connectTo(host, port, 2000, recvTimeoutMs);
      if (s == net::BAD_SOCKET) return s;
      std::string req = "GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\n\r\n";
      reader = std::make_unique<Reader>(s);
      std::string line;
      if (!net::sendAll(s, req.data(), req.size()) || !reader->readLine(line) ||
          line.find(" 200") == std::string::npos) {
        net::closeSocket(s);
        return net::BAD_SOCKET;
      }
      return s;
    }

  }

  MjpegStream::~MjpegStream() {
    stop = true;
    wake.notify_all();
    if (worker.joinable()) worker.join();
  }

  bool MjpegStream::open(const std::string& url) {
    if (!net::parseHttpUrl(url, host, port, path)) return false;
    worker = std::thread(&MjpegStream::run, this);
    // On attend la première image pour savoir si le flux répond
    std::unique_lock<std::mutex> lock(mtx);
    return wake.wait_for(lock, std::chrono::seconds(5), [&] { return hasNew || stop.load(); }) && hasNew;
  }

  bool MjpegStream::read(cv::Mat& frame, long& frameId, int timeoutMs) {
    std::vector<unsigned char> jpeg;
    {
      std::unique_lock<std::mutex> lock(mtx);
      if (!wake.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return hasNew; }))
        return false;
      jpeg.swap(latest);
      frameId = latestId;
      hasNew = false;
    }
    frame = cv::imdecode(jpeg, cv::IMREAD_COLOR);
    return !frame.empty();
  }

  void MjpegStream::run() {
    using namespace std::chrono_literals;
    bool warned = false;
    while (!stop) {
      std::unique_ptr<Reader> reader;
      net::socket_t s = httpRequest(host, port, path, 5000, reader);
      if (s == net::BAD_SOCKET) {
        if (!warned) {
          std::cerr << "Flux camera : " << host << ":" << port << path
                    << " injoignable, nouvel essai..." << std::endl;
          warned = true;
        }
        std::this_thread::sleep_for(500ms);
        continue;
      }
      warned = false;

      std::string line;
      while (reader->readLine(line) && !line.empty()) {}  // fin des en-têtes HTTP

      while (!stop) {
        // Frontière "--xxx" puis en-têtes de la partie
        do { if (!reader->readLine(line)) goto disconnected; } while (line.rfind("--", 0) != 0);
        long length = -1, id = -1;
        while (reader->readLine(line) && !line.empty()) {
          if (startsWithNoCase(line, "Content-Length:")) length = std::stol(headerValue(line));
          else if (startsWithNoCase(line, "X-Frame-Id:")) id = std::stol(headerValue(line));
        }
        if (length <= 0 || length > 20'000'000) goto disconnected;

        std::vector<unsigned char> jpeg((size_t)length);
        if (!reader->readExact(jpeg.data(), jpeg.size())) goto disconnected;
        {
          std::lock_guard<std::mutex> lock(mtx);
          latest.swap(jpeg);  // l'image précédente non lue est abandonnée
          latestId = id;
          hasNew = true;
        }
        wake.notify_all();
      }
    disconnected:
      net::closeSocket(s);
      if (!stop) std::cerr << "Flux camera : connexion perdue, reconnexion..." << std::endl;
    }
  }

  bool MjpegStream::httpGet(const std::string& url, std::string& body) {
    std::string host, path;
    int port;
    if (!net::parseHttpUrl(url, host, port, path)) return false;
    std::unique_ptr<Reader> reader;
    net::socket_t s = httpRequest(host, port, path, 3000, reader);
    if (s == net::BAD_SOCKET) return false;
    std::string line;
    long length = -1;
    while (reader->readLine(line) && !line.empty())
      if (startsWithNoCase(line, "Content-Length:")) length = std::stol(headerValue(line));
    bool ok = length > 0;
    if (ok) {
      body.resize((size_t)length);
      ok = reader->readExact((unsigned char*)body.data(), body.size());
    }
    net::closeSocket(s);
    return ok;
  }

}
