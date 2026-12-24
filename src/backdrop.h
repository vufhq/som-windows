#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "gpu.h"

// The full player's backdrop: the song's cover, filling the window, blurred by 80 points and a little more
// colourful. It is worked out from a small copy when the cover or the window changes, not every frame.
namespace som {

class Backdrop {
public:
  static constexpr int kSide = 96;
  // A small square copy of a picture, for Draw. `pixels` is RGBA.
  static std::vector<uint8_t> Shrink(const uint8_t* pixels, int width, int height);
  // `key` names the picture, and `little` is its copy. `scale` is pixels a point, and `zoom` how much of the
  // middle fills the box: at 1.6, five eighths of it.
  void Draw(ImDrawList* dl, ImVec2 min, ImVec2 max, float scale, const std::string& key, const std::vector<uint8_t>& little, float opacity = 1, float zoom = 1);

private:
  std::string key_;
  float sigma_ = 0;
  gpu::Texture texture_;
};

} // namespace som
