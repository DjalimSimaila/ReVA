/**
 * @file audio.hpp
 * @brief Lecture audio (miniaudio) : musique de la map, métronome et sons de frappe.
 */
#ifndef AUDIO_HPP
#define AUDIO_HPP

#include <memory>
#include <string>

namespace reva {

  /// Musique + sons. Sans périphérique audio (ou sans miniaudio à la compilation), toutes
  /// les méthodes sont sans effet : le jeu reste jouable.
  class AudioPlayer {
    public:
      AudioPlayer();
      ~AudioPlayer();

      bool loadMusic(const std::string& path);
      /// Boucle rythmique synthétisée (4 temps), calée sur le temps 0 de la map.
      bool useMetronome(double bpm);

      /// Suit l'horloge du jeu : démarre, arrête et recale la musique si besoin.
      void sync(double songTime, bool running);

      void playHit(bool strong);
      void playMiss();
      /// 0 = muet (son joué par le casque), 1 = normal.
      void setVolume(float volume);

    private:
      struct Impl;
      std::unique_ptr<Impl> impl_;
  };

}

#endif // AUDIO_HPP
