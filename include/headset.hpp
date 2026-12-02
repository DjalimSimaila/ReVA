#ifndef HEADSET_HPP
#define HEADSET_HPP

#include <opencv2/core.hpp>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace reva {

  // Envoie la pose de la feuille au casque (app Unity "SheetPoseReceiver", port 8081).
  // Une ligne texte par image traitée :
  //   P <frameId> <trouvée 0/1> <r00 r01 r02 r10 r11 r12 r20 r21 r22> <tx ty tz>\n
  // R et t (en mètres) passent du repère de la feuille à celui de la caméra (convention
  // OpenCV). frameId est celui reçu dans le flux caméra (X-Frame-Id) : le casque retrouve
  // ainsi où il était au moment de la prise de vue.
  // L'envoi tourne dans un thread : sendPose() ne bloque jamais la boucle principale.
  class HeadsetLink {
    public:
      // address : "ip" ou "ip:port" (port 8081 par défaut)
      explicit HeadsetLink(const std::string& address);
      ~HeadsetLink();

      HeadsetLink(const HeadsetLink&) = delete;
      HeadsetLink& operator=(const HeadsetLink&) = delete;

      // rvec/tvec : sortie de solvePnP, tvec en mm (unités de a4ObjectPoints)
      void sendPose(long frameId, bool found, const cv::Mat& rvec, const cv::Mat& tvec);
      bool connected() const { return isConnected; }

    private:
      void run();

      std::string host;
      int port = 8081;

      std::thread worker;
      std::mutex mtx;
      std::condition_variable wake;
      std::string pending;  // dernier message pas encore envoyé
      bool hasPending = false;
      std::atomic<bool> stop{false};
      std::atomic<bool> isConnected{false};
  };

}

#endif
