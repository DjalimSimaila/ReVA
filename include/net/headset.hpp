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
  //
  // sendMirror() envoie l'image du jeu telle que la fenêtre la dessine, vue de dessus de la
  // feuille (voir glPollMirrorFrame) :
  //   T <largeur px> <hauteur px> <zone largeur m> <zone hauteur m> <octets>\n<JPEG>
  // Le JPEG fait 2 x largeur : couleur à gauche, alpha (gris) à droite, haut de l'image =
  // haut de la feuille. Comme les poses, une image pas encore partie est remplacée.
  class HeadsetLink {
    public:
      // address : "ip" ou "ip:port" (port 8081 par défaut)
      explicit HeadsetLink(const std::string& address);
      ~HeadsetLink();

      HeadsetLink(const HeadsetLink&) = delete;
      HeadsetLink& operator=(const HeadsetLink&) = delete;

      // rvec/tvec : sortie de solvePnP, tvec en mm (unités de a4ObjectPoints)
      void sendPose(long frameId, bool found, const cv::Mat& rvec, const cv::Mat& tvec);
      // rgba : de bas en haut (glReadPixels) ; region en mm. Encodé dans le thread d'envoi.
      void sendMirror(const cv::Mat& rgba, float regionWmm, float regionHmm);
      bool connected() const { return isConnected; }

    private:
      void run();

      std::string host;
      int port = 8081;

      std::thread worker;
      std::mutex mtx;
      std::condition_variable wake;
      std::string pending;  // dernière pose pas encore envoyée
      bool hasPending = false;
      cv::Mat mirror;       // dernière image du jeu pas encore envoyée
      float mirrorW = 0.f, mirrorH = 0.f;
      bool hasMirror = false;
      std::atomic<bool> stop{false};
      std::atomic<bool> isConnected{false};
  };

}

#endif
