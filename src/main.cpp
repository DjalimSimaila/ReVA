#include "prediction.hpp"
#include <iostream>
#include <opencv2/core.hpp>
#include <opencv2/core/types.hpp>
#include <opencv2/highgui.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <cv_compat.hpp>
#include <opencv2/features2d.hpp>
#include <opencv2/videoio.hpp>
#include <opencv2/video/tracking.hpp>
#include <vector>
#include <algorithm>
#include <utils.hpp>
#include <pose.hpp>
#include <headset.hpp>
#include <mjpeg_stream.hpp>
#include <fstream>
#include <memory>

//"http://10.120.19.36:4747/video",cv::CAP_FFMPEG
// Usage : ./CoursOpenCv [video] [camera.yaml] [casque]
//   video  : fichier, index de webcam ("0"), /dev/videoN ou URL (ex. caméra du Quest :
//            http://<ip-quest>:8080/  ou  http://127.0.0.1:8080/ avec adb forward)
//   camera.yaml : calibration, ou "auto" pour la demander à l'app Quest (<url>/calib.yaml)
//   casque : "ip" ou "ip:port" de l'app Quest à qui envoyer la pose de la feuille (port 8081)
int main(int argc, char* argv[]) {
  std::string videoPath = argc > 1 ? argv[1] : "../videos/prof.mp4";
  std::string camPath = argc > 2 ? argv[2] : "../input_camera.yaml";
  std::unique_ptr<reva::HeadsetLink> headset;
  if (argc > 3) headset = std::make_unique<reva::HeadsetLink>(argv[3]);

  std::vector<PointPredictor> pf(4);
  std::vector<cv::Point2f> predictedPosition(4);

  // Argument numérique ("0", "1"...) = index de webcam, sinon fichier / URL / /dev/videoN
  bool isWebcam = !videoPath.empty() && std::all_of(videoPath.begin(), videoPath.end(), ::isdigit);
  bool isHttp = videoPath.rfind("http://", 0) == 0;
  bool isLive = isWebcam || isHttp || videoPath.rfind("rtsp", 0) == 0 || videoPath.rfind("/dev/", 0) == 0;

  // Flux HTTP : d'abord notre lecteur MJPEG (numéros d'image de l'app Quest),
  // sinon OpenCV/FFmpeg (DroidCam, caméras IP...)
  reva::MjpegStream questStream;
  bool useQuestStream = isHttp && questStream.open(videoPath);
  cv::VideoCapture cap;
  if (!useQuestStream) {
    if (isWebcam)
      cap.open(std::stoi(videoPath));
    else if (isLive)
      cap.open(videoPath, cv::CAP_FFMPEG);
    else
      cap.open(videoPath);
    if (!cap.isOpened()) {
      std::cerr << "Impossible d'ouvrir : " << videoPath << std::endl;
      return 1;
    }
  }

  long frameId = -1, frameCounter = 0;
  auto grab = [&](cv::Mat& f) -> bool {
    if (useQuestStream) return questStream.read(f, frameId);
    if (!cap.read(f)) {
      if (isLive) return false;
      cap.set(cv::CAP_PROP_POS_FRAMES, 0);  // fichier : on boucle
      if (!cap.read(f)) return false;
    }
    frameId = frameCounter++;
    return true;
  };

  if (camPath == "auto") {
    // L'app Quest connaît les paramètres exacts de sa caméra : on les récupère
    std::string base = videoPath.substr(0, videoPath.find('/', 7));
    std::string yaml;
    if (!isHttp || !reva::MjpegStream::httpGet(base + "/calib.yaml", yaml)) {
      std::cerr << "Calibration auto impossible : " << base << "/calib.yaml" << std::endl;
      return 1;
    }
    camPath = "../quest_camera.yaml";
    std::ofstream(camPath) << yaml;
    std::cout << "Calibration du casque enregistree dans " << camPath << std::endl;
  }

  cv::Mat frame;
  if (!grab(frame)) {
    std::cerr << "Aucune image recue de : " << videoPath << std::endl;
    return 1;
  }
  if (frame.rows > LARGECONST || frame.cols > LARGECONST)
    cv::resize(frame, frame, cv::Size(), REDUCTIONFACTOR, REDUCTIONFACTOR);

  // Taille des images APRÈS réduction : c'est elle que K doit décrire.
  cv::Size frameSize = frame.size();
  CameraParams cam;
  if (!loadCameraParams(camPath, cam, frameSize)) return 1;
  std::cout << "K =\n" << cam.K << "\ndist = " << cam.dist << std::endl;
  std::cout << "Video Params : \n "
    << "width : " << frame.cols << "\n "
    << "hight : " << frame.rows << "\n "
    << std::endl;


  double fps = useQuestStream ? 0 : cap.get(cv::CAP_PROP_FPS);
  // Source en direct : read() attend déjà la prochaine image, pas besoin de temporiser
  int delay = isLive ? 1 : (fps > 0 ? (int)(1000.0 / fps) : 30);
  cv::namedWindow("A_good_name", cv::WINDOW_AUTOSIZE);

  if (!glCubeInit(cam, frameSize)) return 1;

  std::vector<std::vector<cv::Point>> pointHist;


  std::vector<cv::Point> quad;
  std::vector<cv::Point> prevQuad;
  cv::Point seed(frame.cols / 2, frame.rows / 2);
  while (true) {
    if (!grab(frame)) {
      std::cerr << "Plus d'images de la source" << std::endl;
      break;
    }

    cv::Mat small;
    if (frame.rows > LARGECONST || frame.cols > LARGECONST){
      cv::resize(frame, frame, cv::Size(), REDUCTIONFACTOR, REDUCTIONFACTOR);
    }

    bool found = false;  // feuille trouvée sur cette image ?
    cv::Mat rvec, tvec;  // sa pose (si trouvée)

    // Croissance de région
    cv::Mat black = growRegion(frame, seed, 30, 8);

    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(black, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    
    if (!contours.empty()) {
      auto biggest = *std::max_element(contours.begin(), contours.end(),
          [](auto& a, auto& b){ return cv::contourArea(a) < cv::contourArea(b); });
      std::vector<cv::Point> hull, quad;
      cv::convexHull(biggest, hull);
      double peri = cv::arcLength(hull, true);
      for (double eps = 0.02; eps <= 0.06 && quad.size() != 4; eps += 0.01)
        cv::approxPolyDP(hull, quad, eps * peri, true);

      // cv::polylines(frame, quad, true, {0, 255, 255}, 2);  // un seul contour : polylines
      cv::drawContours(frame, quad, -1,{0,255,255});

      if (quad.size() == 4) {
        // 1) Ordre cohérent des coins (doit correspondre aux points 3D)
        std::vector<cv::Point2f> corners = orderCorners(quad);

        seed = cv::Point2f((quad[0].x + quad[2].x)/ 2, (quad[0].y + quad[2].y)/2);

        for(int i = 0; i < 4; i++){
          predictedPosition[i] = pf[i].predict();
          cv::Mat measurement = (cv::Mat_<float>(2, 1) << corners[i].x, corners[i].y);
          pf[i].correct(measurement);
        }
        // 2) Raffinement sub-pixel sur l'image en niveaux de gris
        cv::Mat gray = toGrayScale(frame);
        cv::cornerSubPix(gray, corners, cv::Size(7, 7), cv::Size(-1, -1),
            cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::COUNT, 30, 0.01));

        // 3) Pose de la feuille
        double err = 0;
        found = estimatePose(corners, cam, rvec, tvec, &err);
        if (found) {
          drawCube(frame, cam, rvec, tvec, 100.f);
          cv::putText(frame,
              cv::format("dist=%.0f mm  reproj=%.2f px", cv::norm(tvec), err),
              {10, 30}, cv::FONT_HERSHEY_SIMPLEX, 0.8, {0, 255, 255}, 2);
        }
        for (int i = 0; i < 4; ++i) {
          cv::circle(frame, predictedPosition[i], 2, cv::Scalar(0, 255, 0), -1); // Predicted position in green
          cv::circle(frame, corners[i], 1, cv::Scalar(0, 0, 255), cv::FILLED);
          cv::putText(frame, std::to_string(i), corners[i] + cv::Point2f(8, -8),
              cv::FONT_HERSHEY_SIMPLEX, 0.7, {0, 0, 255}, 2);
        }
      }
    }
    cv::circle(frame, seed, 10, cv::Scalar(255, 255, 0), -1); // Predicted position in green
    prevQuad = quad;
    quad.clear();

    imshow("mask", black);
    imshow("A_good_name", frame);
    if (headset) headset->sendPose(frameId, found, rvec, tvec);
    if (!glCubeDraw(found, rvec, tvec)) break;  

    int key = cv::waitKey(delay);
    if (key == 27 || key == 'q') break;
    if (key == ' ') cv::waitKey(0);  // pause
  }
  glCubeClose();
  return 0;
}
