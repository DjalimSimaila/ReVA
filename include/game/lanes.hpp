/**
 * @file lanes.hpp
 * @brief Géométrie des couloirs de notes dans le plan de la feuille.
 */
#ifndef LANES_HPP
#define LANES_HPP

namespace reva {

  /// Couloirs des notes, dans le plan de la feuille : X vers la droite, Y vers le haut
  /// (écran). Unité libre (mm sur PC, m dans le casque : quest/.../RhythmHeadsetView.cs
  /// reprend la même construction).
  ///
  /// Une note part à "reach" du centre, dans la direction de son côté, et glisse en ligne
  /// droite jusqu'au centre, qu'elle atteint à l'instant exact de la note. Le rendu choisit
  /// reach pour que le départ soit au bord de la vue (voir viewReach) : les notes arrivent
  /// des côtés de l'écran / du champ de vision.
  struct Vec2f {
    float x = 0.f, y = 0.f;
  };

  /// Direction (0 haut, 1 bas, 2 gauche, 3 droite) -> vecteur unitaire vers l'extérieur.
  Vec2f laneOutward(int dir);
  /// Distance du centre au bord de la feuille dans cette direction.
  float laneEdge(int dir, float halfW, float halfH);

  /// remaining = temps restant / temps d'approche : 0 = centre, 1 = départ (à reach).
  /// Négatif : la note dépasse le centre (ratée), dans le prolongement du couloir.
  Vec2f lanePoint(int dir, float reach, double remaining);

  /// Plus petite distance (pas "step") à partir du bord de la feuille où le point du
  /// couloir sort de la vue, d'après visible(x, y) ; plafonnée à maxReach.
  template <class Visible>
  float viewReach(int dir, float edge, float step, float maxReach, Visible visible) {
    const Vec2f o = laneOutward(dir);
    for (float d = edge; d < maxReach; d += step)
      if (!visible(o.x * d, o.y * d)) return d;
    return maxReach;
  }

}

#endif // LANES_HPP
