#include "pose/trackingThread.hpp"

namespace reva {

  TrackingThread::TrackingThread(VisionProcessor& vision)
      : vision_(vision), tracker_(vision),
        captureThread_(&TrackingThread::captureLoop, this),
        visionThread_(&TrackingThread::visionLoop, this) {}

  TrackingThread::~TrackingThread() {
    {
      // Sous verrou : sinon la notification peut tomber entre le test et l'attente.
      std::lock_guard<std::mutex> lock(frameMutex_);
      stop_ = true;
    }
    frameReady_.notify_all();
    if (captureThread_.joinable()) captureThread_.join();
    if (visionThread_.joinable()) visionThread_.join();
  }

  void TrackingThread::captureLoop() {
    // Un fichier n'a pas de rythme propre : on le lit à sa cadence nominale.
    const double period = vision_.isLive() ? 0.0
        : 1.0 / (vision_.getFps() > 1.0 ? vision_.getFps() : 30.0);
    auto next = std::chrono::steady_clock::now();

    while (!stop_) {
      long id = -1;
      cv::Mat frame = vision_.getFrame(&id);
      const double t = monotonicSec();
      if (frame.empty()) break;
      ++captured_;
      {
        std::lock_guard<std::mutex> lock(frameMutex_);
        frame_ = frame;
        frameTime_ = t;
        frameId_ = id;
        hasFrame_ = true;
      }
      frameReady_.notify_one();
      if (period > 0.0) {
        next += std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(period));
        std::this_thread::sleep_until(next);
      }
    }
    {
      std::lock_guard<std::mutex> lock(frameMutex_);
      ended_ = true;
    }
    frameReady_.notify_all();
  }

  void TrackingThread::visionLoop() {
    while (!stop_) {
      cv::Mat frame;
      double t;
      long id;
      {
        std::unique_lock<std::mutex> lock(frameMutex_);
        frameReady_.wait(lock, [&] { return hasFrame_ || stop_ || ended_; });
        if (!hasFrame_) return;
        frame = frame_;
        t = frameTime_;
        id = frameId_;
        hasFrame_ = false;
      }

      if (recalibrate_.exchange(false)) tracker_.recalibrate();
      if (flipX_.exchange(false)) tracker_.tilt().flipX();
      if (flipY_.exchange(false)) tracker_.tilt().flipY();

      const double t0 = monotonicSec();
      TrackResult res = tracker_.process(frame, t);
      res.procMs = (monotonicSec() - t0) * 1000.0;
      res.frameId = id;
      const std::vector<TapEvent> taps = tracker_.tilt().takeTaps();

      std::lock_guard<std::mutex> lock(resultMutex_);
      result_ = std::move(res);
      hasResult_ = true;
      taps_.insert(taps_.end(), taps.begin(), taps.end());
    }
  }

  bool TrackingThread::poll(TrackResult& out) {
    std::lock_guard<std::mutex> lock(resultMutex_);
    if (!hasResult_) return false;
    out = std::move(result_);
    result_ = TrackResult();
    hasResult_ = false;
    return true;
  }

  std::vector<TapEvent> TrackingThread::takeTaps() {
    std::lock_guard<std::mutex> lock(resultMutex_);
    std::vector<TapEvent> out;
    out.swap(taps_);
    return out;
  }

}
