#include "backdrop.h"
#include <algorithm>
#include <cmath>

namespace som {

std::vector<uint8_t> Backdrop::Shrink(const uint8_t* pixels, int width, int height) {
  std::vector<uint8_t> out((size_t)kSide * kSide * 4, 255);
  if (width <= 0 || height <= 0) return out;
  for (int y = 0; y < kSide; ++y)
    for (int x = 0; x < kSide; ++x) {
      const int x0 = x * width / kSide, x1 = std::max(x0 + 1, (x + 1) * width / kSide), y0 = y * height / kSide, y1 = std::max(y0 + 1, (y + 1) * height / kSide);
      for (int c = 0; c < 3; ++c) {
        unsigned sum = 0;
        for (int j = y0; j < y1; ++j)
          for (int i = x0; i < x1; ++i) sum += pixels[((size_t)j * width + i) * 4 + c];
        out[((size_t)y * kSide + x) * 4 + c] = (uint8_t)(sum / (unsigned)((x1 - x0) * (y1 - y0)));
      }
    }
  return out;
}

void Backdrop::Draw(ImDrawList* dl, ImVec2 min, ImVec2 max, float scale, const std::string& key, const std::vector<uint8_t>& little, float opacity, float zoom) {
  const float width = max.x - min.x, height = max.y - min.y, side = std::max(width, height); // the cover fills the box
  if (width < 1 || height < 1 || little.size() != (size_t)kSide * kSide * 4) return;
  const float sigma = std::round(80 * scale / side * kSide * 16) / 16;
  if (key != key_ || sigma != sigma_ || !texture_) {
    key_ = key;
    sigma_ = sigma;
    std::vector<float> now(little.size()), next(little.size());
    for (size_t i = 0; i < little.size(); i += 4) {
      const float r = little[i], g = little[i + 1], b = little[i + 2], l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
      now[i] = std::clamp(l + (r - l) * 1.2f, 0.0f, 255.0f);
      now[i + 1] = std::clamp(l + (g - l) * 1.2f, 0.0f, 255.0f);
      now[i + 2] = std::clamp(l + (b - l) * 1.2f, 0.0f, 255.0f);
    }
    const int reach = std::min(kSide, (int)std::ceil(sigma * 3));
    std::vector<float> weights((size_t)reach + 1);
    float total = 0;
    for (int i = 0; i <= reach; ++i) total += (weights[(size_t)i] = std::exp(-0.5f * i * i / (sigma * sigma))) * (i ? 2 : 1);
    for (const int step : {1, kSide}) { // across, then down; past the edge the edge goes on
      for (int line = 0; line < kSide; ++line)
        for (int at = 0; at < kSide; ++at) {
          float sum[3]{};
          for (int k = -reach; k <= reach; ++k) {
            const size_t from = (size_t)(std::clamp(at + k, 0, kSide - 1) * step + line * (kSide / step == 1 ? 1 : kSide)) * 4;
            const float w = weights[(size_t)std::abs(k)];
            for (int c = 0; c < 3; ++c) sum[c] += now[from + (size_t)c] * w;
          }
          const size_t to = (size_t)(at * step + line * (kSide / step == 1 ? 1 : kSide)) * 4;
          for (int c = 0; c < 3; ++c) next[to + (size_t)c] = sum[c] / total;
        }
      std::swap(now, next);
    }
    std::vector<uint8_t> pixels(little.size(), 255);
    for (size_t i = 0; i < pixels.size(); i += 4)
      for (size_t c = 0; c < 3; ++c) pixels[i + c] = (uint8_t)std::clamp(now[i + c] + 0.5f, 0.0f, 255.0f);
    texture_ = gpu::MakeTexture(kSide, kSide, DXGI_FORMAT_R8G8B8A8_UNORM, gpu::Read, pixels.data(), kSide * 4);
  }
  if (!texture_) return;
  const ImVec2 spare((1 - width / side / zoom) / 2, (1 - height / side / zoom) / 2);
  dl->AddImage(texture_.Id(), min, max, spare, {1 - spare.x, 1 - spare.y}, IM_COL32(255, 255, 255, (int)(std::clamp(opacity, 0.0f, 1.0f) * 255 + 0.5f)));
}

} // namespace som
