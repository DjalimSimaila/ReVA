/**
 * @file mjpeg_stream.hpp
 * @brief Lecteur de flux MJPEG HTTP numéroté (caméra du Quest).
 */
#ifndef REVA_MJPEG_STREAM_HPP
#define REVA_MJPEG_STREAM_HPP

#include <opencv2/core.hpp>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace reva {

  /// Lecteur du flux caméra de l'app Quest (multipart/x-mixed-replace).
  /// Contrairement à cv::VideoCapture, il lit l'en-tête X-Frame-Id de chaque image :
  /// le casque en a besoin pour savoir où il était au moment de la prise de vue.
  /// Un thread lit le réseau en continu et ne garde que la dernière image :
  /// si le traitement est plus lent que la caméra, la latence ne s'accumule pas.
  class MjpegStream {
    public:
      MjpegStream() = default;
      ~MjpegStream();
      MjpegStream(const MjpegStream&) = delete;
      MjpegStream& operator=(const MjpegStream&) = delete;

      bool open(const std::string& url);
      /// Attend une nouvelle image (timeout en ms). frameId = -1 si le flux n'en fournit pas.
      bool read(cv::Mat& frame, long& frameId, int timeoutMs = 3000);

      /// GET HTTP simple (pour récupérer /calib.yaml)
      static bool httpGet(const std::string& url, std::string& body);

    private:
      void run();

      std::string host, path;
      int port = 80;
      std::thread worker;
      std::mutex mtx;
      std::condition_variable wake;
      std::vector<unsigned char> latest;
      long latestId = -1;
      bool hasNew = false;
      std::atomic<bool> stop{false};
      std::atomic<bool> alive{false};
  };

}

#endif
