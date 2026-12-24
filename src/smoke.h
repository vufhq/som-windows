#pragma once
#include <random>
#include "gpu.h"

// The smoke behind som's top-level pages: a small Navier-Stokes fluid that a wandering point keeps
// stirring, drawn in the accent colour wherever it moves fastest. The shaders are in shaders/smoke.hlsl.
//
// The grid has 0.4 cells per point and steps 60 times a second whatever the frame rate, so the motion
// looks the same on any display.
namespace som {

struct Vec3 { float x = 0, y = 0, z = 0; bool operator==(const Vec3&) const = default; };

// The point that stirs the fluid: it glides towards a random spot, then picks another. It keeps to the
// upper part of the page, where the smoke shows.
class Stirrer {
public:
  static constexpr float kSpeed = 0.45f; // in screen widths (of 2) a second
  static constexpr float kBoost = 2.4f;
  Stirrer() : random_(std::random_device{}()) { PickTarget(); }
  struct Move { ImVec2 position, movement; };
  Move Step(float seconds);

private:
  void PickTarget();
  std::mt19937 random_;
  ImVec2 position_{0, -0.3f}, target_{0, -0.3f};
};

class Smoke {
public:
  // Five stops from dark to light, and the page under the smoke (sRGB, 0...1).
  struct Palette {
    Vec3 stops[5];
    Vec3 background;
    // Black, a deep shade, a mid shade, the colour itself and a light tint.
    static Palette Around(Vec3 accent, Vec3 background);
  };
  static constexpr float kCellsPerPoint = 0.4f;
  static constexpr double kStepsPerSecond = 60;
  static constexpr int kWarmUpSteps = 180; // run before the first frame, so a page opens on smoke already moving

  Palette palette = Palette::Around({1, 1, 1}, {});
  float strength = 0.6f; // how much colour shows where the fluid moves fastest, 0...1
  float fadeFrom = 0.35f; // where it starts fading into the page, as a share of the height
  float grain = 0.035f;

  static bool Available() { return gpu::HasCompute(); }

  // Sizes the grid for a view of this many points. Motion already under way carries over.
  void Resize(float width, float height);
  // How many steps are due after `seconds` more; at most four at once.
  int Steps(double seconds);
  void Run(int count);
  void DrawInto(const gpu::Texture& target); // for the tests

  // Moves it on to now and draws it into a page. `scale` is pixels a point; `still` holds it.
  void Draw(ImDrawList* dl, ImVec2 min, ImVec2 max, float scale, double now, bool still);

private:
  struct Grid {
    int width = 0, height = 0;
    gpu::Texture velocity, velocityNext, divergence, pressure, pressureNext;
  };
  ID3D11Buffer* Colours(float width, float height);
  Grid grid_;
  Stirrer stirrer_;
  double time_ = 0, owed_ = 0, last_ = -1;
  unsigned seed_ = 0;
  bool warm_ = false;
  gpu::Constants step_, colour_;
};

} // namespace som
