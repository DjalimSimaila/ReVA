/**
 * @file headset.hpp
 * @brief Liaison réseau vers l'application Quest (pose, image miroir, son).
 */
#ifndef HEADSET_HPP
#define HEADSET_HPP

#include <opencv2/core.hpp>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace reva {

  /// Envoie la pose de la feuille au casque (app Unity "SheetPoseReceiver", port 8081).
  /// Une ligne texte par image traitée :
  /// @verbatim
  ///   P <frameId> <trouvée 0/1> <r00 r01 r02 r10 r11 r12 r20 r21 r22> <tx ty tz>\n
  /// @endverbatim
  /// R et t (en mètres) passent du repère de la feuille à celui de la caméra (convention
  /// OpenCV). frameId est celui reçu dans le flux caméra (X-Frame-Id) : le casque retrouve
  /// ainsi où il était au moment de la prise de vue.
  /// L'envoi tourne dans un thread : sendPose() ne bloque jamais la boucle principale.
  ///
  /// sendMirror() envoie l'image du jeu telle que la fenêtre la dessine, vue de dessus de la
  /// feuille (voir glPollMirrorFrame) :
  /// @verbatim
  ///   T <largeur px> <hauteur px> <zone largeur m> <zone hauteur m> <octets>\n<PNG RGBA>
  /// @endverbatim
  /// Haut de l'image = haut de la feuille, fond transparent. Comme les poses, une image
  /// pas encore partie est remplacée par la suivante.
  ///
  /// Son (joué par le casque, calé sur l'horloge du jeu) :
  /// @verbatim
  ///   A <octets> <décalage s>\n<fichier>   musique de la map, à chaque (re)connexion
  ///   W <i> <octets>\n<fichier>            sons : 0 frappe, 1 frappe forte, 2 raté
  ///   C <temps musical s> <avance 0/1>     horloge, ~20 fois par seconde (dernière valeur)
  ///   S <i>                                jouer le son i
  /// @endverbatim
  /// A, W et S partent tous, dans l'ordre (file) ; C est remplacé par le plus récent.
  ///
  /// Dans l'autre sens, le casque envoie les boutons de ses manettes (une ligne chacun) :
  /// @verbatim
  ///   K <U|D|L|R|E|B|M>   haut, bas, gauche, droite, valider (A/X, gâchette),
  ///                       retour (B/Y), menu (bouton menu de la manette gauche)
  /// @endverbatim
  class HeadsetLink {
    public:
      /// address : "ip" ou "ip:port" (port 8081 par défaut)
      explicit HeadsetLink(const std::string& address);
      ~HeadsetLink();

      HeadsetLink(const HeadsetLink&) = delete;
      HeadsetLink& operator=(const HeadsetLink&) = delete;

      /// rvec/tvec : sortie de solvePnP, tvec en mm (unités de a4ObjectPoints)
      void sendPose(long frameId, bool found, const cv::Mat& rvec, const cv::Mat& tvec);
      /// rgba : de bas en haut (glReadPixels) ; region en mm. Encodé dans le thread d'envoi.
      void sendMirror(const cv::Mat& rgba, float regionWmm, float regionHmm);
      /// Message à ne pas perdre (fichier, événement) : mis en file, envoyé dans l'ordre.
      void sendReliable(std::string bytes);
      /// Horloge du jeu : seule la plus récente compte.
      void sendClock(double songTime, bool running);
      bool connected() const { return isConnected; }
      /// Vrai une fois après chaque (re)connexion : renvoyer les fichiers son.
      bool takeConnected() { return justConnected.exchange(false); }
      /// Boutons des manettes reçus depuis le dernier appel (lettres du message K).
      std::string takeButtons();

    private:
      void run();

      std::string host;
      int port = 8081;

      std::thread worker;
      std::mutex mtx;
      std::condition_variable wake;
      std::string pending;  ///< dernière pose pas encore envoyée
      bool hasPending = false;
      cv::Mat mirror;       ///< dernière image du jeu pas encore envoyée
      float mirrorW = 0.f, mirrorH = 0.f;
      bool hasMirror = false;
      std::string reliable;  ///< file : fichiers son, événements
      std::string clock;     ///< dernière horloge pas encore envoyée
      std::string buttons;   ///< boutons reçus du casque, pas encore lus (sous mtx)
      std::atomic<bool> justConnected{false};
      std::atomic<bool> stop{false};
      std::atomic<bool> isConnected{false};
  };

}

#endif
