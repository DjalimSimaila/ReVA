/**
 * @file config.hpp
 * @brief Paramètres réglables du projet, regroupés dans le namespace reva::config.
 *
 * Toutes les valeurs « magiques » partagées entre modules (dimensions de la feuille,
 * résolution de travail, croissance de région, chemins par défaut, codes couleur...)
 * sont ici : un réglage se fait à un seul endroit.
 */
#ifndef REVA_CONFIG_HPP
#define REVA_CONFIG_HPP

/**
 * @namespace reva
 * @brief Code du projet ReVA : vision, pose, jeu, réseau.
 *
 * Les fonctions de rendu OpenGL (renderer.hpp) et de calibration (pose.hpp) sont dans
 * l'espace global pour des raisons historiques.
 */
namespace reva {

/// @brief Paramètres réglables (constantes de compilation).
namespace config {

  /// @name Feuille A4 (marqueur)
  ///@{
  constexpr float A4_LONG_MM = 297.f;   ///< grand côté de la feuille (mm)
  constexpr float A4_SHORT_MM = 210.f;  ///< petit côté de la feuille (mm)
  ///@}

  /// @name Vision
  ///@{
  /// Plus grand côté des images de travail (px) : les images plus grandes sont réduites.
  constexpr int MAX_WORKING_SIDE = 640;
  /// Croissance de région : tolérance de saturation (0-255).
  constexpr int GROW_SATURATION_TOL = 15;
  /// Croissance de région : pas d'échantillonnage (px).
  constexpr int GROW_STEP = 8;
  /// Cadence de lecture d'une image fixe ou d'une vidéo sans fps connu (images/s).
  constexpr double FILE_DEFAULT_FPS = 30.0;
  ///@}

  /// @name Suivi
  ///@{
  constexpr double FORGET_SEC = 0.5;      ///< feuille perdue plus longtemps : coins oubliés
  constexpr int SHEET_DOUBT_FRAMES = 10;  ///< frames avant de changer portrait/paysage
  constexpr double SHEET_DOUBT_PX = 1.0;  ///< marge d'erreur de reprojection (px)
  ///@}

  /// @name Scène AR de démonstration (touche C)
  ///@{
  constexpr float AR_CUBE_SIDE_MM = 100.f;    ///< arête du cube posé sur la feuille
  constexpr float AR_AXIS_LENGTH_MM = 120.f;  ///< longueur des axes X/Y/Z
  constexpr float AR_CORNER_RADIUS_MM = 10.f; ///< rayon des cercles aux coins
  /// Code couleur des coins 0..3 (TL, TR, BR, BL), RGB 0..1. Le même code est utilisé
  /// dans la fenêtre OpenGL, la fenêtre de debug OpenCV et l'outil reva_bench.
  constexpr float CORNER_RGB[4][3] = {
      {1.00f, 0.25f, 0.25f},  // 0 : haut-gauche, rouge
      {0.25f, 0.90f, 0.25f},  // 1 : haut-droit, vert
      {0.30f, 0.50f, 1.00f},  // 2 : bas-droit, bleu
      {1.00f, 0.85f, 0.20f},  // 3 : bas-gauche, jaune
  };
  ///@}

  /// @name Enregistrement vidéo (touche E, option --enregistrer)
  ///@{
  constexpr double RECORD_FPS = 30.0;  ///< cadence du fichier produit
  constexpr int RECORD_MAX_SIDE = 1280; ///< plus grand côté de la vidéo (px), redimensionnée au-delà
  ///@}

  /// @name Valeurs par défaut de la ligne de commande
  ///@{
  constexpr const char* DEFAULT_SOURCE = "0";
  constexpr const char* DEFAULT_CAMERA_YAML = "../input_camera.yaml";
  /// Dossier parcouru par le menu (voir game/mapCatalog.hpp) quand aucune map n'est donnée.
  constexpr const char* MAPS_DIR = "../assets/maps";
  /// Classements de toutes les maps (voir game/leaderboard.hpp), ouvrable dans Excel.
  constexpr const char* LEADERBOARD_PATH = "../assets/leaderboard.csv";
  constexpr const char* DEFAULT_LATENCY_MS = "140";
  ///@}

  /// @name Mode VR (touche B, option --vr)
  ///@{
  /// Skybox : croix horizontale 4x3 (rangée du milieu : gauche, avant, droite, arrière).
  constexpr const char* SKYBOX_PATH = "../assets/skybox.png";
  ///@}

}  // namespace config
}  // namespace reva

#endif  // REVA_CONFIG_HPP
