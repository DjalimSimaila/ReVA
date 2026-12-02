#include <opencv2/core/types.hpp>
#include <opencv2/opencv.hpp>

#include <iostream>
#include <vector>

// Usage : ./calibrate [dossier_images] [sortie.yaml]
// Une calibration par caméra ET par mode (webcam, DroidCam...).
int main(int argc, char* argv[])
{
    const std::string imageDir = argc > 1 ? argv[1] : "images";
    const std::string outPath = argc > 2 ? argv[2] : "camera_calibration.yaml";

    const cv::Size boardSize(13, 9);

    const cv::TermCriteria criteria(
        cv::TermCriteria::EPS + cv::TermCriteria::MAX_ITER,
        30,
        0.001
    );

    std::vector<cv::Point3f> objp;

    // Même ordre que findChessboardCorners : ligne par ligne, boardSize.width par ligne.
    for (int j = 0; j < boardSize.height; ++j)
    {
        for (int i = 0; i < boardSize.width; ++i)
        {
            objp.emplace_back(
                static_cast<float>(i),
                static_cast<float>(j),
                0.0f
            );
        }
    }

    // Points 3D et points 2D pour toutes les images
    std::vector<std::vector<cv::Point3f>> objpoints;
    std::vector<std::vector<cv::Point2f>> imgpoints;

    std::vector<cv::String> images;
    cv::glob(imageDir + "/*.jpg", images);

    cv::Size imageSize; 

    for (const auto& filename : images)
    {
        cv::Mat img = cv::imread(filename);
        cv::Mat gray;
        cv::cvtColor(img, gray, cv::COLOR_BGR2GRAY);
        imageSize = cv::Size(gray.cols,gray.rows);

        std::vector<cv::Point2f> corners;

        // Recherche des coins du damier
        bool found = cv::findChessboardCorners(
            gray,
            boardSize,
            corners
        );

        if (found)
        {
            objpoints.push_back(objp);

            // Raffinement des coins
            cv::cornerSubPix(
                gray,
                corners,
                cv::Size(11, 11),
                cv::Size(-1, -1),
                criteria
            );

            imgpoints.push_back(corners);

            // Affichage des coins detectes
            cv::drawChessboardCorners(
                img,
                boardSize,
                corners,
                found
            );
        }
        cv::imshow("img", img);
        cv::waitKey(300);
    }

    cv::destroyAllWindows();
    std::cout << "Damier trouve sur " << imgpoints.size() << "/" << images.size()
              << " images" << std::endl;
    if (imgpoints.size() < 3)
    {
        std::cerr << "Pas assez d'images exploitables." << std::endl;
        return 1;
    }
    cv::Mat cameraMatrix;             // mtx
    cv::Mat distCoeffs;               // dist
    std::vector<cv::Mat> rvecs;       // rvecs
    std::vector<cv::Mat> tvecs;       // tvecs
    double ret = cv::calibrateCamera(
        objpoints, 
        imgpoints, 
        imageSize, 
        cameraMatrix, 
        distCoeffs, 
        rvecs, 
        tvecs
    );
    std::cout << "Erreur RMS : " << ret << " px (viser < 1)\n" << cameraMatrix << std::endl;
    if (ret > 1.0)
        std::cerr << "ATTENTION : calibration mauvaise, ne pas l'utiliser." << std::endl;

    cv::FileStorage fs(outPath, cv::FileStorage::WRITE);
    if (!fs.isOpened())
    {
        std::cerr << "Impossible d'ecrire " << outPath << std::endl;
        return 1;
    }
    // Résolution de calibration : nécessaire pour mettre K à l'échelle.
    fs << "image_width" << imageSize.width;
    fs << "image_height" << imageSize.height;
    fs << "rms" << ret;
    fs << "camera_matrix" << cameraMatrix;
    fs << "distortion_coefficients" << distCoeffs;
    fs.release();
    return 0;
}
