cmake_minimum_required(VERSION 3.10)
project(CoursOpenCv)

file(GLOB_RECURSE SRC src/*)
file(GLOB_RECURSE HEADERS include/*)

add_executable(CoursOpenCv ${LIB_HEADERS} ${HEADERS} ${SRC})

find_package( OpenCV REQUIRED )
include_directories( ${OpenCV_INCLUDE_DIRS} )

# nlohmann_json est header-only : si le paquet est trouvé on lie la cible importée,
# sinon l'include <nlohmann/json.hpp> fonctionne via les chemins de l'environnement nix.
find_package(nlohmann_json QUIET)

set(OpenGL_GL_PREFERENCE GLVND)  
find_package(OpenGL REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLFW REQUIRED glfw3)
pkg_check_modules(GLEW REQUIRED glew)

target_link_directories(CoursOpenCv PUBLIC .)
target_link_libraries(CoursOpenCv ${OpenCV_LIBS} ${GLFW_LINK_LIBRARIES} ${GLEW_LINK_LIBRARIES} OpenGL::GL)
if(nlohmann_json_FOUND)
  target_link_libraries(CoursOpenCv nlohmann_json::nlohmann_json)
endif()
target_include_directories(CoursOpenCv PUBLIC include ${OpenCV_INCLUDE_DIRS} ${GLFW_INCLUDE_DIRS} ${GLEW_INCLUDE_DIRS})
