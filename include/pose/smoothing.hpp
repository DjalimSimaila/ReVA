/**
 * @file smoothing.hpp
 * @brief Continuité de la numérotation des coins et lissage temporel de la pose.
 */
#ifndef SMOOTHING_HPP
#define SMOOTHING_HPP

#include <opencv2/core.hpp>
#include <vector>

namespace reva {

  /// Continuité temporelle de l'ordre des coins + lissage de la pose (rvec/tvec).
  /// Sépare bien les deux étapes : orderContinuously() pour les coins image,
  /// smooth() pour la pose 3D calculée ensuite par estimatePose.
  class PoseSmoother {
    public:
      PoseSmoother(double cornerThresholdRatio = 0.40,
                   double translationTau = 0.055,
                   double rotationTau = 0.048,
                   double maxTranslationJump = 300.0,
                   double maxAngleJumpDeg = 35.0);

      /// Réordonne les coins (déjà triés par orderCorners) par permutation cyclique
      /// pour qu'ils désignent les mêmes coins physiques que la frame précédente.
      /// newSheet = true si l'écart est trop grand (feuille perdue puis retrouvée).
      std::vector<cv::Point2f> orderContinuously(const std::vector<cv::Point2f>& corners,
                                                 bool* newSheet = nullptr);

      /// Mémorise les coins raffinés (sub-pixel) servant de référence à la frame suivante.
      void setPreviousCorners(const std::vector<cv::Point2f>& corners);

      /// Lissage de la pose. À n'appeler que si la feuille a été trouvée.
      /// dt : temps depuis la frame précédente (s) ; les constantes de temps (tau) rendent
      /// le lissage indépendant du framerate.
      void smooth(const cv::Mat& rvecIn, const cv::Mat& tvecIn,
                  cv::Mat& rvecOut, cv::Mat& tvecOut, double dt = 1.0 / 30.0);

      /// Oublie coins et pose : la prochaine feuille repart de l'ordre écran.
      void reset() { prevCorners_.clear(); resetPose(); }

      /// Signale une frame sans détection : la prochaine pose sera acceptée sans rejet.
      void markLost();

      /// Nombre de rejets consécutifs (debug / diagnostic).
      int rejectedCount() const { return rejectedCount_; }

      /// Au-delà de ce nombre de rejets d'affilée, on resynchronise sur la pose brute :
      /// évite un deadlock si le PnP a changé de solution (miroir) ou si la feuille a
      /// bougé très vite (l'état lissé resterait sinon figé pour toujours).
      static constexpr int maxConsecutiveRejections = 3;

      const std::vector<cv::Point2f>& previousCorners() const { return prevCorners_; }
      bool hasPreviousCorners() const { return prevCorners_.size() == 4; }

      /// Pose lissée de la frame précédente, si elle existe ET que cette frame avait
      /// une détection. nullptr au premier frame, après une nouvelle feuille (reset)
      /// ou après markLost : estimatePose se rabat alors sur la reprojection.
      const cv::Mat* previousRvec() const {
        return (hasSmoothPose_ && prevFrameFound_) ? &rvecSmooth_ : nullptr;
      }
      const cv::Mat* previousTvec() const {
        return (hasSmoothPose_ && prevFrameFound_) ? &tvecSmooth_ : nullptr;
      }

    private:
      void resetPose();

      double cornerThresholdRatio_;
      double translationTau_;
      double rotationTau_;
      double maxTranslationJump_;
      double maxAngleJumpDeg_;

      std::vector<cv::Point2f> prevCorners_;

      bool hasSmoothPose_ = false;
      bool prevFrameFound_ = false;
      int rejectedCount_ = 0;
      cv::Mat tvecSmooth_;
      cv::Mat rvecSmooth_;
      cv::Vec4d quatSmooth_ = cv::Vec4d(1.0, 0.0, 0.0, 0.0);
  };

}

#endif // SMOOTHING_HPP
