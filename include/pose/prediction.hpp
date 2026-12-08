/**
 * @file prediction.hpp
 * @brief Filtre de Kalman 2D (position + vitesse) appliqué à chaque coin de la feuille.
 */
#ifndef POINT_PREDICTOR
#define POINT_PREDICTOR
#include <opencv2/core.hpp>
#include <opencv2/video/tracking.hpp>

class PointPredictor{
  public:
    PointPredictor();
    void reset();
    void correct(cv::Mat measurement);
    cv::Point2f predict();
  private:
    cv::KalmanFilter KF{4, 2, 0, CV_32F};
};

#endif // !POINT_PREDICTOR
