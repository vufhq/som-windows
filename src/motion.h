#pragma once
#include <algorithm>
#include <cmath>

// SwiftUI's timing curves, so movement here has the same feel. `t` runs from 0 to 1.
namespace som::motion {

// The curve CSS calls cubic-bezier(x1, y1, x2, y2).
inline float Bezier(float t, float x1, float y1, float x2, float y2) {
  t = std::clamp(t, 0.0f, 1.0f);
  if (t <= 0 || t >= 1) return t;
  const auto at = [](float s, float a, float b) { return ((1 - 3 * b + 3 * a) * s + (3 * b - 6 * a)) * s * s + 3 * a * s; };
  float low = 0, high = 1, s = t;
  for (int i = 0; i < 20; ++i) { // x only ever rises, so halving always finds it
    if (at(s, x1, x2) < t) low = s;
    else high = s;
    s = (low + high) / 2;
  }
  return at(s, y1, y2);
}
inline float EaseOut(float t) { return Bezier(t, 0, 0, 0.58f, 1); }
inline float EaseIn(float t) { return Bezier(t, 0.42f, 0, 1, 1); }
inline float EaseInOut(float t) { return Bezier(t, 0.42f, 0, 0.58f, 1); }

// A spring `seconds` after its target moved from 0 to 1: .spring(response:dampingFraction:).
inline float Spring(float seconds, float response, float damping) {
  if (seconds <= 0) return 0;
  const float w = 6.2831853f / response;
  if (damping >= 1) return 1 - std::exp(-w * seconds) * (1 + w * seconds);
  const float wd = w * std::sqrt(1 - damping * damping);
  return 1 - std::exp(-damping * w * seconds) * (std::cos(wd * seconds) + damping * w / wd * std::sin(wd * seconds));
}

} // namespace som::motion
