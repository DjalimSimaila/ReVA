#include "net/headset.hpp"
#include "net/net.hpp"

#include "cv_compat.hpp"

#include <chrono>
#include <cstdio>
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

  namespace {
    // Couleur | alpha côte à côte, en JPEG, haut de l'image en premier.
    std::string encodeMirror(const cv::Mat& rgbaBottomUp, float wmm, float hmm) {
      cv::Mat rgba, bgr, alpha, gray3;
      cv::flip(rgbaBottomUp, rgba, 0);
      cv::cvtColor(rgba, bgr, cv::COLOR_RGBA2BGR);
      cv::extractChannel(rgba, alpha, 3);
      cv::cvtColor(alpha, gray3, cv::COLOR_GRAY2BGR);
      cv::Mat both;
      cv::hconcat(bgr, gray3, both);
      std::vector<unsigned char> jpg;
      cv::imencode(".jpg", both, jpg, {cv::IMWRITE_JPEG_QUALITY, 85});
      char head[128];
      std::snprintf(head, sizeof(head), "T %d %d %.4f %.4f %zu\n", rgba.cols, rgba.rows,
                    wmm / 1000.0, hmm / 1000.0, jpg.size());
      return std::string(head) + std::string(jpg.begin(), jpg.end());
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
      isConnected = true;

      std::string msg;
      cv::Mat frame;
      float fw = 0.f, fh = 0.f;
      bool sendFrame = false;
      while (!stop) {
        {
          std::unique_lock<std::mutex> lock(mtx);
          wake.wait(lock, [&] { return hasPending || hasMirror || stop.load(); });
          if (stop) break;
          msg.clear();
          if (hasPending) msg = pending;
          hasPending = false;
          if (hasMirror) frame = mirror.clone(), fw = mirrorW, fh = mirrorH;
          sendFrame = hasMirror;
          hasMirror = false;
        }
        if (sendFrame) msg += encodeMirror(frame, fw, fh);
        if (!net::sendAll(s, msg.data(), msg.size())) {
          std::cerr << "Casque : connexion perdue" << std::endl;
          break;
        }
      }
      isConnected = false;
      net::closeSocket(s);
    }
  }

}
