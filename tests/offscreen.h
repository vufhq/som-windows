#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "gpu.h"

// Draws ImGui frames into a picture instead of a window, on Direct3D's own software renderer, so what the
// app draws can be checked on any PC, and looked at.
namespace offscreen {

struct Pixel {
  int r, g, b;
  bool operator==(const Pixel&) const = default;
  int Sum() const { return r + g + b; }
  int DistanceTo(const Pixel& o) const { return abs(r - o.r) + abs(g - o.g) + abs(b - o.b); }
};
struct Picture {
  int width = 0, height = 0;
  std::vector<Pixel> pixels;
  const Pixel& At(int x, int y) const { return pixels[(size_t)y * width + x]; }
  void Save(const std::wstring& path) const; // as a PNG
};

class Screen {
public:
  // `scale` is pixels a point. Fonts come from third_party/inter.
  Screen(int width, int height, float scale = 1);
  ~Screen();
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;
  // Runs one frame, 1/60 s after the last, with `build` between ImGui's NewFrame and Render. Without `draw` it is
  // laid out, and nothing more.
  void Frame(const std::function<void()>& build, ImU32 clear = IM_COL32(12, 12, 16, 255), bool draw = true);
  Picture Read() const { return Read(target_); }
  static Picture Read(const som::gpu::Texture& texture);
  float scale;
  double time = 0;

private:
  som::gpu::Texture target_;
};

} // namespace offscreen
