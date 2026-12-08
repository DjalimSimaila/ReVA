/**
 * @file cv_compat.hpp
 * @brief Compatibilité des en-têtes OpenCV 4 / OpenCV 5.
 */
#pragma once
#include <opencv2/imgproc.hpp>

#if __has_include(<opencv2/geometry.hpp>)      // OpenCV 5.0 (MSYS2)
  #include <opencv2/geometry.hpp>
  #if __has_include(<opencv2/calib.hpp>)
    #include <opencv2/calib.hpp>
  #endif
#elif __has_include(<opencv2/3d.hpp>)          // OpenCV 5 pré-version
  #include <opencv2/3d.hpp>
  #include <opencv2/calib.hpp>
#else                                          // OpenCV 4
  #include <opencv2/calib3d.hpp>
#endif