#include "game/lanes.hpp"

namespace reva {

  Vec2f laneOutward(int dir) {
    switch (dir) {
      case 0: return {0.f, 1.f};
      case 1: return {0.f, -1.f};
      case 2: return {-1.f, 0.f};
      default: return {1.f, 0.f};
    }
  }

  float laneEdge(int dir, float halfW, float halfH) {
    return dir <= 1 ? halfH : halfW;
  }

  Vec2f lanePoint(int dir, float reach, double remaining) {
    const Vec2f o = laneOutward(dir);
    const float d = reach * (float)remaining;
    return {o.x * d, o.y * d};
  }

}
