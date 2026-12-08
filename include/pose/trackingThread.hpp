/**
 * @file trackingThread.hpp
 * @brief Threads de capture et de vision : le rendu n'attend jamais la caméra.
 */
#ifndef TRACKING_THREAD_HPP
#define TRACKING_THREAD_HPP

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include "pose/tracker.hpp"

namespace reva {

  /// Horloge commune (monotone), en secondes.
  inline double monotonicSec() {
    return std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
  }

  /// Deux threads : capture (toujours l'image la plus récente, datée) et vision.
  /// Le rendu n'attend donc jamais la caméra.
  class TrackingThread {
    public:
      explicit TrackingThread(VisionProcessor& vision);
      ~TrackingThread();

      /// Dernier résultat s'il est nouveau depuis le dernier appel.
      bool poll(TrackResult& out);
      /// Taps accumulés : aucun n'est perdu même si un résultat a été sauté.
      std::vector<TapEvent> takeTaps();
      bool ended() const { return ended_; }
      /// Nombre d'images lues sur la source depuis le début (cadence caméra).
      long capturedFrames() const { return captured_; }

      void recalibrate() { recalibrate_ = true; }
      void flipX() { flipX_ = true; }
      void flipY() { flipY_ = true; }

    private:
      void captureLoop();
      void visionLoop();

      VisionProcessor& vision_;
      SheetTracker tracker_;
      std::atomic<bool> stop_{false}, ended_{false};
      std::atomic<bool> recalibrate_{false}, flipX_{false}, flipY_{false};
      std::atomic<long> captured_{0};

      std::mutex frameMutex_;
      std::condition_variable frameReady_;
      cv::Mat frame_;
      double frameTime_ = 0.0;
      long frameId_ = -1;
      bool hasFrame_ = false;

      std::mutex resultMutex_;
      TrackResult result_;
      bool hasResult_ = false;
      std::vector<TapEvent> taps_;

      std::thread captureThread_, visionThread_;  ///< en dernier : démarrent après le reste
  };

}

#endif // TRACKING_THREAD_HPP
