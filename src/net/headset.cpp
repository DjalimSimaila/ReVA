#include "net/headset.hpp"
#include "net/net.hpp"

#include "cv_compat.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <iostream>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace reva {

  HeadsetLink::HeadsetLink(const std::string& address) : host(address) {
    auto colon = address.rfind(':');
    if (colon != std::string::npos) {
      host = address.substr(0, colon);
      port = std::stoi(address.substr(colon + 1));
    }
    worker = std::thread(&HeadsetLink::run, this);
  }

  HeadsetLink::~HeadsetLink() {
    stop = true;
    wake.notify_all();
    if (worker.joinable()) worker.join();
  }

  void HeadsetLink::sendPose(long frameId, bool found, const cv::Mat& rvec, const cv::Mat& tvec) {
    if (!isConnected) return;
    char msg[512];
    if (found && !rvec.empty() && !tvec.empty()) {
      cv::Mat R;
      cv::Rodrigues(rvec, R);
      R.convertTo(R, CV_64F);
      cv::Mat t;
      tvec.convertTo(t, CV_64F);
      const double* r = R.ptr<double>();
      std::snprintf(msg, sizeof(msg),
          "P %ld 1 %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.5f %.5f %.5f\n",
          frameId, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8],
          t.at<double>(0) / 1000.0, t.at<double>(1) / 1000.0, t.at<double>(2) / 1000.0);
    } else {
      std::snprintf(msg, sizeof(msg), "P %ld 0\n", frameId);
    }
    {
      std::lock_guard<std::mutex> lock(mtx);
      pending = msg;  // écrase le message précédent s'il n'est pas encore parti
      hasPending = true;
    }
    wake.notify_one();
  }

  void HeadsetLink::sendMirror(const cv::Mat& rgba, float regionWmm, float regionHmm) {
    if (!isConnected || rgba.empty()) return;
    {
      std::lock_guard<std::mutex> lock(mtx);
      rgba.copyTo(mirror);
      mirrorW = regionWmm;
      mirrorH = regionHmm;
      hasMirror = true;
    }
    wake.notify_one();
  }

  void HeadsetLink::sendReliable(std::string bytes) {
    if (!isConnected) return;
    {
      std::lock_guard<std::mutex> lock(mtx);
      reliable += bytes;
    }
    wake.notify_one();
  }

  std::string HeadsetLink::takeButtons() {
    std::lock_guard<std::mutex> lock(mtx);
    std::string out;
    out.swap(buttons);
    return out;
  }

  void HeadsetLink::sendClock(double songTime, bool running) {
    if (!isConnected) return;
    char line[64];
    std::snprintf(line, sizeof(line), "C %.4f %d\n", songTime, running ? 1 : 0);
    {
      std::lock_guard<std::mutex> lock(mtx);
      clock = line;
    }
    wake.notify_one();
  }

  namespace {
    // PNG RGBA (transparence comprise), haut de l'image en premier.
    std::string encodeMirror(const cv::Mat& rgbaBottomUp, float wmm, float hmm) {
      cv::Mat rgba, bgra;
      cv::flip(rgbaBottomUp, rgba, 0);
      cv::cvtColor(rgba, bgra, cv::COLOR_RGBA2BGRA);
      std::vector<unsigned char> png;
      cv::imencode(".png", bgra, png, {cv::IMWRITE_PNG_COMPRESSION, 1});
      char head[128];
      std::snprintf(head, sizeof(head), "T %d %d %.4f %.4f %zu\n", rgba.cols, rgba.rows,
                    wmm / 1000.0, hmm / 1000.0, png.size());
      return std::string(head) + std::string(png.begin(), png.end());
    }
  }

  void HeadsetLink::run() {
    using namespace std::chrono_literals;
    bool warned = false;

    while (!stop) {
      net::socket_t s = net::connectTo(host, port, 2000);
      if (s == net::BAD_SOCKET) {
        if (!warned) {
          std::cerr << "Casque : connexion a " << host << ":" << port
                    << " impossible, nouvel essai en arriere-plan..." << std::endl;
          warned = true;
        }
        for (int i = 0; i < 10 && !stop; ++i) std::this_thread::sleep_for(100ms);
        continue;
      }
      std::cout << "Casque connecte (" << host << ":" << port << ")" << std::endl;
      warned = false;
      {
        // Ce qui attendait visait l'ancienne connexion : main renvoie les fichiers.
        std::lock_guard<std::mutex> lock(mtx);
        reliable.clear();
        clock.clear();
      }
      isConnected = true;
      justConnected = true;

      std::string msg;
      std::string incoming;  // lignes du casque pas encore complètes
      cv::Mat frame;
      float fw = 0.f, fh = 0.f;
      bool sendFrame = false;
      while (!stop) {
        // Boutons des manettes (K x), lus sans bloquer : l'attente ci-dessous est bornée.
        char in[256];
        int n;
        while ((n = net::recvReady(s, in, sizeof(in))) > 0) {
          incoming.append(in, (size_t)n);
          size_t nl;
          while ((nl = incoming.find('\n')) != std::string::npos) {
            const std::string line = incoming.substr(0, nl);
            incoming.erase(0, nl + 1);
            if (line.size() >= 3 && line[0] == 'K' && line[1] == ' ') {
              std::lock_guard<std::mutex> lock(mtx);
              buttons += line[2];
            }
          }
          if (incoming.size() > 4096) incoming.clear();
        }
        if (n == 0 || n == -1) {
          std::cerr << "Casque : connexion perdue" << std::endl;
          break;
        }
        {
          std::unique_lock<std::mutex> lock(mtx);
          wake.wait_for(lock, 20ms, [&] {
            return hasPending || hasMirror || !reliable.empty() || !clock.empty() || stop.load();
          });
          if (stop) break;
          msg.swap(reliable);
          reliable.clear();
          msg += clock;
          clock.clear();
          if (hasPending) msg += pending;
          hasPending = false;
          if (hasMirror) frame = mirror.clone(), fw = mirrorW, fh = mirrorH;
          sendFrame = hasMirror;
          hasMirror = false;
        }
        if (sendFrame) msg += encodeMirror(frame, fw, fh);
        if (msg.empty()) continue;  // réveil périodique : seulement lire les boutons
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = net::sendAll(s, msg.data(), msg.size());
        if (std::getenv("REVA_NET_STATS")) {
          static double sumMs = 0, maxMs = 0, bytes = 0;
          static int batches = 0, frames = 0;
          static auto last = std::chrono::steady_clock::now();
          const double ms = std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - t0).count();
          sumMs += ms; maxMs = std::max(maxMs, ms); bytes += msg.size(); ++batches;
          frames += sendFrame;
          const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - last).count();
          if (el > 2.0) {
            std::printf("[net] %.1f lots/s, %.1f images/s, %.0f Ko/s, envoi moy %.1f ms max %.1f ms\n",
                        batches / el, frames / el, bytes / 1024 / el, sumMs / batches, maxMs);
            std::fflush(stdout);
            sumMs = maxMs = bytes = 0; batches = frames = 0; last = std::chrono::steady_clock::now();
          }
        }
        if (!ok) {
          std::cerr << "Casque : connexion perdue" << std::endl;
          break;
        }
      }
      isConnected = false;
      net::closeSocket(s);
    }
  }

}
