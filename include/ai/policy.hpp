/**
 * @file policy.hpp
 * @brief IA joueur : politique de tilt apprise par imitation (tools/train.py).
 *
 * Observation : les LOOKAHEAD prochaines notes non jugées (comme frames.csv), chacune
 * codée [présente, dt/dt_scale, one-hot direction (4), durée de hold/hold_scale].
 * Sortie : tilt continu (droite, haut) en degrés, à donner à un TiltDetector
 * (TiltDetector::feed) qui en tire les appuis/relâchements comme pour un humain.
 *
 * Réseau : couches linéaires, tanh entre elles. Aucune allocation par image.
 */
#ifndef POLICY_HPP
#define POLICY_HPP

#include <string>
#include <vector>

#include "game/game.hpp"

namespace reva {

  class TiltPolicy {
    public:
      static constexpr int LOOKAHEAD = 8;  ///< = DatasetRecorder::LOOKAHEAD
      static constexpr int PER_NOTE = 7;
      static constexpr int INPUTS = LOOKAHEAD * PER_NOTE;

      struct Norm {
        double tilt = 30.0;  ///< sortie du réseau x tilt = degrés
        double dt = 2.0;     ///< secondes
        double hold = 1.0;   ///< secondes
      };

      /// Charge dir/policy.bin et dir/policy.json, puis vérifie le vecteur de contrôle
      /// écrit par train.py (même sortie qu'en Python). Faux + message si échec.
      bool load(const std::string& dir, std::string* error = nullptr);
      /// Poids seuls (format de train.py:write_bin), normalisation par défaut.
      bool loadWeights(const std::string& binPath, std::string* error = nullptr);
      void setNorm(const Norm& n) { norm_ = n; }
      bool loaded() const { return !layers_.empty(); }

      /// Construit l'observation au temps musical songTime.
      void observe(const std::vector<Note>& notes, double songTime);
      /// Tilt (degrés) pour la dernière observation.
      void act(double& rightDeg, double& upDeg);

      /// Passe avant brute : x[INPUTS] -> y[2] (sortie normalisée).
      void forward(const float* x, float* y);
      const std::vector<float>& input() const { return input_; }

    private:
      struct Layer {
        int in = 0, out = 0;
        std::vector<float> w, b;  ///< w[out][in]
      };
      std::vector<Layer> layers_;
      std::vector<float> input_ = std::vector<float>(INPUTS, 0.0f);
      std::vector<float> bufA_, bufB_;
      Norm norm_;
      int cursor_ = 0;  ///< première note non jugée
  };

}

#endif // POLICY_HPP
