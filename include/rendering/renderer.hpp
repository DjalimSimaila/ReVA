/**
 * @file renderer.hpp
 * @brief API de rendu OpenGL : fenêtre, passthrough, scène AR, jeu, HUD, capture.
 */
#ifndef RENDERER_HPP
#define RENDERER_HPP

#include <GL/glew.h>
#include <array>
#include <opencv2/core.hpp>
#include <string>
#include <vector>

#include "pose/pose.hpp"

namespace reva {
  class RhythmGame;
  class TiltDetector;
}

bool glCubeInit(const CameraParams& cam, cv::Size size);
/// Titre et position de la fenêtre (duel : une fenêtre par joueur, côte à côte).
void glSetWindowTitle(const std::string& title);
void glSetWindowPos(int x, int y);
bool glCubeDraw(bool found, const cv::Mat& rvec, const cv::Mat& tvec);
void glCubeClose();

/// Passthrough : affiche le frame BGR de la caméra en fond de la scène 3D.
/// La conversion RGB + retournement vertical et l'upload sont faits dans glCube.cpp.
void glCubeSetBackground(const cv::Mat& bgrFrame);
void glCubeToggleBackground();
bool glCubeBackgroundEnabled();

/// Mode VR (touche B, option --vr) : la skybox config::SKYBOX_PATH (croix 4x3) remplace
/// l'image caméra en fond, fixe par rapport à la caméra. Dans l'image du jeu envoyée au
/// casque, la feuille est alors dessinée en blanc sous les notes. Faux (et mode inchangé)
/// si la skybox n'a pas pu être chargée.
bool glSetVrMode(bool enabled);
bool glVrMode();

/// Commandes globales lues dans le callback GLFW (fenêtre OpenGL).
bool glPollPassthroughToggle();  ///< touche P
bool glPollPauseToggle();        ///< touche Espace
bool glPollTiltPlaneToggle();    ///< touche T

/// Autre touche (code GLFW) pressée depuis le dernier appel.
bool glPollKey(int key);

/// Saisie de texte : les touches n'agissent plus comme raccourcis (sauf Entrée, Tab, F12 et
/// Échap) et les caractères tapés sont mis en file pour glTakeText.
void glSetTextInput(bool enabled);
/// Texte tapé depuis le dernier appel (UTF-8) ; '\b' : effacer un caractère.
std::string glTakeText();

/// Lignes de texte (ASCII) centrées par-dessus la scène ; vide = rien.
void glSetHud(const std::vector<std::string>& lines);

/// Panneau d'informations (ASCII) en haut à gauche, par exemple les FPS (touche F) ; vide =
/// rien. Dessiné dans la fenêtre et dans l'image du jeu envoyée au casque.
void glSetInfo(const std::vector<std::string>& lines);

/// Affiche/masque le plan de référence du tilt et les axes de la feuille.
void glCubeToggleTiltPlane();
bool glCubeTiltPlaneEnabled();

/// Jeu en vue de dessus fixe (flèches dans le plan de référence, sans suivre la feuille).
void glCubeToggleFlatGame();
bool glCubeFlatGame();
bool glPollFlatGameToggle();  ///< touche G

/// Jeu de rythme : le pointeur, les dimensions courantes de la feuille et l'horloge
/// sont fournis par main à chaque frame. glCubeDraw dessine le jeu après la feuille,
/// avant le swap des buffers. tilt oriente la flèche centrale et l'état "pressed".
void glCubeSetGame(const reva::RhythmGame* game, const reva::TiltDetector* tilt,
                   const SheetFrame& sheet, double nowSec);

/// Rendu du jeu (sprites texturés dans le plan de la feuille).
bool glRhythmInit();
void glRhythmDraw(const reva::RhythmGame& game, const reva::TiltDetector* tilt,
                  double nowSec, const std::array<bool, 4>& keyHeld);
void glRhythmClose();
/// Temps d'approche des notes (s). wide : les notes partent du bord de l'image ; sinon de
/// 20 mm après le bord de la feuille.
void glRhythmSetView(double approachSec, bool wide);

/// Entrées clavier (callback GLFW) : taps en file d'attente + état des touches.
bool glRhythmPollTap(int* dirOut, bool* pressOut);
bool glRhythmPollReset();
void glRhythmKeyStates(std::array<bool, 4>& out);

/// Miroir pour le casque : la couche jeu de la fenêtre (sprites, HUD), vue de dessus de
/// la feuille, ~30 fois par seconde. rgba : de bas en haut (glReadPixels), fond
/// transparent ; region : taille couverte en mm, centrée sur la feuille.
struct MirrorFrame {
  cv::Mat rgba;
  float regionW = 0.f, regionH = 0.f;
};
void glSetMirror(bool enabled);
bool glPollMirrorFrame(MirrorFrame& out);

/// Scène AR de démonstration (touche C) : cube éclairé (Blinn-Phong) posé sur la feuille,
/// axes X/Y/Z du repère de la feuille et cercles aux 4 coins (code couleur
/// reva::config::CORNER_RGB, le même que dans la fenêtre de debug OpenCV).
void glCubeToggleArScene();
void glCubeSetArScene(bool enabled);
bool glCubeArSceneEnabled();

/// Enregistrement vidéo de la fenêtre OpenGL (touche E, option --enregistrer) : chaque
/// image est lue par glReadPixels, convertie en BGR, retournée et redimensionnée, puis
/// écrite par cv::VideoWriter à cadence fixe (config::RECORD_FPS). .mp4 : codec mp4v,
/// sinon MJPG (.avi conseillé). Faux si le fichier ne peut pas être créé.
bool glStartRecording(const std::string& path);
void glStopRecording();
bool glIsRecording();

/// Charge un PNG en texture RGBA (retournement vertical inclus). faux si échec.
bool glTexLoad(const std::string& pngPath, GLuint* texOut, int* wOut, int* hOut);

#endif // RENDERER_HPP
