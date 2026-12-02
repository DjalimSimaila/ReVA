#ifndef HEADSET_SYNC_HPP
#define HEADSET_SYNC_HPP

#include <string>
#include <vector>

#include "game/game.hpp"

namespace reva {

  // Ce que le PC affiche, à recopier dans le casque.
  struct HeadsetFrame {
    double songTime = 0.0;   // temps musical courant (s)
    bool running = false;    // l'horloge avance (ni pause ni décompte)
    int phase = 0;           // GameSession::Phase
    double countdown = 0.0;  // décompte de reprise restant (s)
    double approach = 2.0;   // temps d'approche des notes (s)
    bool wideView = true;    // notes venant des bords de la vue (sinon courtes)
    float tiltDeg = 0.f;     // inclinaison (0 = haut, 90 = droite)
    int activeDir = -1;      // direction tenue, -1 si aucune
    float sheetW = 297.f, sheetH = 210.f;  // feuille vue par le PC (mm)
  };

  // Protocole texte vers l'app Quest (même connexion que les poses "P", une ligne par
  // message). Lu par quest/ReVAQuest/Assets/ReVA/Scripts/RhythmHeadsetView.cs.
  //   M <n> <t> <dir> <fin> ...   la map : n notes (fin = 0 si note simple)
  //   N <i> <état>                état de la note i : 0 à venir, 1 tenue, 2 finie,
  //                               3 tenue mais relâchée (délai de grâce)
  //   J <jugement> <dir>          nouveau jugement (0 Perfect .. 4 Miss)
  //   G <temps> <avance 0/1> <phase> <décompte> <approche> <large 0/1> <tilt>
  //     <dir tenue> <largeur> <hauteur> <score> <combo> <pv> <précision>
  // Les M/N/J doivent tous arriver (file) ; G est renvoyé ~60 fois par seconde.
  class HeadsetSync {
    public:
      // resync : (re)connexion du casque -> map et état complet renvoyés.
      std::vector<std::string> update(const RhythmGame& game, const HeadsetFrame& f,
                                      double now, bool resync);

      static constexpr double statePeriod = 1.0 / 60.0;

    private:
      std::vector<int> sent_;
      int judged_ = 0;
      double lastState_ = -1e9;
  };

  int noteState(const Note& n);

}

#endif // HEADSET_SYNC_HPP
