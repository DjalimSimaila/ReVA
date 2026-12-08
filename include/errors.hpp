/**
 * @file errors.hpp
 * @brief Exceptions typées du projet.
 *
 * Les erreurs fatales (source introuvable, calibration illisible, map invalide,
 * OpenGL indisponible) sont signalées par une exception dérivée de reva::Error, attrapée
 * dans main() qui affiche un message clair et renvoie un code de sortie propre à chaque
 * type d'erreur.
 */
#ifndef REVA_ERRORS_HPP
#define REVA_ERRORS_HPP

#include <stdexcept>
#include <string>

namespace reva {

  /// @brief Base de toutes les erreurs du projet.
  class Error : public std::runtime_error {
    public:
      explicit Error(const std::string& what) : std::runtime_error(what) {}
      /// Code de sortie du programme pour ce type d'erreur.
      virtual int exitCode() const { return 1; }
  };

  /// @brief Source vidéo (caméra, fichier, image, flux réseau) inutilisable.
  class SourceError : public Error {
    public:
      using Error::Error;
      int exitCode() const override { return 2; }
  };

  /// @brief Fichier de calibration caméra absent ou invalide.
  class CalibrationError : public Error {
    public:
      using Error::Error;
      int exitCode() const override { return 3; }
  };

  /// @brief Map du jeu (JSON) absente, invalide ou vide.
  class MapError : public Error {
    public:
      using Error::Error;
      int exitCode() const override { return 4; }
  };

  /// @brief Initialisation OpenGL / GLFW / textures impossible.
  class GraphicsError : public Error {
    public:
      using Error::Error;
      int exitCode() const override { return 5; }
  };

}  // namespace reva

#endif  // REVA_ERRORS_HPP
