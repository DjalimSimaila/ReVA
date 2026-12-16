cmake_minimum_required(VERSION 3.10)
project(CoursOpenCv)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Sans type explicite, CMake compile en -O0.
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

file(GLOB_RECURSE SRC src/*.cpp)
file(GLOB_RECURSE HEADERS include/*.hpp)

add_executable(CoursOpenCv ${LIB_HEADERS} ${HEADERS} ${SRC})

find_package( OpenCV REQUIRED )
include_directories( ${OpenCV_INCLUDE_DIRS} )

# nlohmann_json est header-only : si le paquet est trouvé on lie la cible importée,
# sinon l'include <nlohmann/json.hpp> fonctionne via les chemins de l'environnement nix.
find_package(nlohmann_json QUIET)

set(OpenGL_GL_PREFERENCE GLVND)  
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLFW REQUIRED glfw3)
pkg_check_modules(GLEW REQUIRED glew)

target_link_directories(CoursOpenCv PUBLIC .)
target_link_libraries(CoursOpenCv ${OpenCV_LIBS} ${GLFW_LINK_LIBRARIES} ${GLEW_LINK_LIBRARIES} OpenGL::GL Threads::Threads ${CMAKE_DL_LIBS} m)
if(nlohmann_json_FOUND)
  target_link_libraries(CoursOpenCv nlohmann_json::nlohmann_json)
endif()
if(WIN32)
  target_link_libraries(CoursOpenCv ws2_32)  # sockets (envoi au casque)
endif()
target_include_directories(CoursOpenCv PUBLIC include ${OpenCV_INCLUDE_DIRS} ${GLFW_INCLUDE_DIRS} ${GLEW_INCLUDE_DIRS})

# Tests de la logique (tilt, pose, horloge, partie) : ni caméra ni fenêtre.
enable_testing()
add_executable(reva_tests tests/tests.cpp
  src/game/game.cpp src/game/session.cpp src/game/lanes.cpp
  src/pose/pose.cpp src/pose/tilt.cpp src/ai/policy.cpp
  src/game/duel.cpp src/net/duelLink.cpp src/net/net.cpp
  src/game/mapCatalog.cpp src/game/menu.cpp src/game/leaderboard.cpp)
target_include_directories(reva_tests PRIVATE include ${OpenCV_INCLUDE_DIRS})
target_link_libraries(reva_tests ${OpenCV_LIBS})
if(nlohmann_json_FOUND)
  target_link_libraries(reva_tests nlohmann_json::nlohmann_json)
endif()
if(WIN32)
  target_link_libraries(reva_tests ws2_32)
endif()
add_test(NAME reva_tests COMMAND reva_tests)

# IA : fait jouer un modèle sur une map, sans caméra ni rendu.
#   ./reva_sim modele/ ../assets/maps/digital-scream/map.json [position|tap]
add_executable(reva_sim tools/simulate.cpp
  src/ai/policy.cpp src/game/game.cpp src/game/session.cpp src/game/mapLoader.cpp
  src/pose/tilt.cpp)
target_include_directories(reva_sim PRIVATE include ${OpenCV_INCLUDE_DIRS})
target_link_libraries(reva_sim ${OpenCV_LIBS})

# Apprentissage par renforcement : le vrai jeu (sans rendu) en bibliothèque pour Python
# (ctypes, tools/rl.py) -> build/libreva_rlenv.so
add_library(reva_rlenv SHARED tools/rlenv.cpp
  src/ai/policy.cpp src/game/game.cpp src/game/session.cpp src/pose/tilt.cpp)
set_target_properties(reva_rlenv PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(reva_rlenv PRIVATE include ${OpenCV_INCLUDE_DIRS})
target_link_libraries(reva_rlenv ${OpenCV_LIBS})

# Validation sur données réelles (image, vidéo, caméra), sans fenêtre OpenGL :
#   ./reva_bench ../data/input.jpg ../data/input_camera.yaml --sortie resultat.png
add_executable(reva_bench tools/bench.cpp
  src/vision/vision.cpp src/vision/growRegion.cpp src/vision/toGrayScale.cpp
  src/vision/findPaperSheet.cpp
  src/pose/pose.cpp src/pose/tracker.cpp src/pose/smoothing.cpp src/pose/tilt.cpp
  src/pose/PointPredictor.cpp
  src/net/mjpeg_stream.cpp src/net/net.cpp)
target_include_directories(reva_bench PRIVATE include ${OpenCV_INCLUDE_DIRS})
target_link_libraries(reva_bench ${OpenCV_LIBS} Threads::Threads)
if(WIN32)
  target_link_libraries(reva_bench ws2_32)
endif()

# Documentation Doxygen : `cmake --build . --target doc` -> <racine>/build/doc/html/index.html
find_package(Doxygen QUIET)
if(DOXYGEN_FOUND)
  add_custom_target(doc
    COMMAND ${DOXYGEN_EXECUTABLE} ${CMAKE_SOURCE_DIR}/Doxyfile
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Generation de la documentation Doxygen"
    VERBATIM)
  add_custom_target(docs DEPENDS doc)  # alias : `make docs` dans build/
else()
  message(STATUS "Doxygen introuvable : cible 'doc' indisponible (doxygen Doxyfile a la main)")
endif()
