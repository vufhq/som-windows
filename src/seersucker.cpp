#include "seersucker.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include "genre.h"
#include "shaders/seersucker_field.h"
#include "shaders/seersucker_post.h"
#include "text.h"

namespace som {
namespace {

constexpr SeersuckerPalette kPalettes[] = {
    {"midnight", {{0.231f, 0.51f, 0.965f}, {0.659f, 0.333f, 0.969f}, {0.133f, 0.827f, 0.933f}, {0.957f, 0.247f, 0.369f}}},
    {"witchlight", {{0.545f, 0.361f, 0.965f}, {0.925f, 0.282f, 0.6f}, {0.298f, 0.733f, 0.91f}, {0.984f, 0.749f, 0.141f}}},
    {"ember", {{0.984f, 0.451f, 0.133f}, {0.957f, 0.247f, 0.369f}, {0.965f, 0.62f, 0.043f}, {0.561f, 0.149f, 0.305f}}},
    {"glacier", {{0.282f, 0.604f, 0.918f}, {0.18f, 0.831f, 0.89f}, {0.682f, 0.886f, 0.973f}, {0.235f, 0.404f, 0.745f}}},
    {"abyssal", {{0.039f, 0.518f, 0.553f}, {0.122f, 0.737f, 0.667f}, {0.616f, 0.918f, 0.776f}, {0.063f, 0.286f, 0.451f}}},
    {"tide", {{0.024f, 0.714f, 0.69f}, {0.298f, 0.851f, 0.706f}, {0.659f, 0.953f, 0.835f}, {0.075f, 0.435f, 0.518f}}},
    {"nocturne", {{0.176f, 0.318f, 0.671f}, {0.255f, 0.518f, 0.835f}, {0.451f, 0.682f, 0.918f}, {0.11f, 0.176f, 0.392f}}},
    {"viridian", {{0.133f, 0.686f, 0.443f}, {0.345f, 0.847f, 0.522f}, {0.722f, 0.953f, 0.667f}, {0.067f, 0.404f, 0.353f}}},
    {"mint", {{0.392f, 0.886f, 0.706f}, {0.612f, 0.949f, 0.788f}, {0.831f, 0.988f, 0.878f}, {0.224f, 0.667f, 0.612f}}},
    {"foundry", {{0.976f, 0.514f, 0.149f}, {0.965f, 0.69f, 0.18f}, {0.996f, 0.835f, 0.42f}, {0.62f, 0.235f, 0.11f}}},
    {"rust", {{0.831f, 0.38f, 0.18f}, {0.682f, 0.247f, 0.18f}, {0.949f, 0.62f, 0.353f}, {0.404f, 0.149f, 0.149f}}},
    {"sodium", {{0.965f, 0.62f, 0.149f}, {0.984f, 0.749f, 0.286f}, {0.996f, 0.871f, 0.553f}, {0.706f, 0.38f, 0.078f}}},
    {"coral", {{0.98f, 0.451f, 0.404f}, {0.992f, 0.604f, 0.451f}, {0.996f, 0.745f, 0.612f}, {0.745f, 0.247f, 0.314f}}},
    {"clay", {{0.882f, 0.486f, 0.353f}, {0.949f, 0.643f, 0.486f}, {0.98f, 0.792f, 0.643f}, {0.58f, 0.286f, 0.235f}}},
    {"wine", {{0.659f, 0.149f, 0.286f}, {0.831f, 0.247f, 0.357f}, {0.541f, 0.18f, 0.451f}, {0.38f, 0.09f, 0.196f}}},
    {"bloom", {{0.965f, 0.404f, 0.612f}, {0.984f, 0.58f, 0.722f}, {0.996f, 0.769f, 0.843f}, {0.741f, 0.235f, 0.471f}}},
    {"fuchsia", {{0.89f, 0.22f, 0.62f}, {0.976f, 0.392f, 0.741f}, {0.659f, 0.286f, 0.89f}, {0.518f, 0.11f, 0.404f}}},
    {"orchid", {{0.612f, 0.443f, 0.847f}, {0.769f, 0.58f, 0.918f}, {0.886f, 0.745f, 0.969f}, {0.42f, 0.298f, 0.643f}}},
    {"amethyst", {{0.494f, 0.318f, 0.831f}, {0.659f, 0.435f, 0.949f}, {0.38f, 0.58f, 0.949f}, {0.29f, 0.18f, 0.561f}}},
    {"umbra", {{0.388f, 0.357f, 0.612f}, {0.533f, 0.475f, 0.737f}, {0.671f, 0.624f, 0.847f}, {0.247f, 0.224f, 0.42f}}},
    {"opal", {{0.58f, 0.776f, 0.949f}, {0.769f, 0.69f, 0.949f}, {0.949f, 0.745f, 0.835f}, {0.682f, 0.918f, 0.871f}}},
    {"sherbet", {{0.984f, 0.706f, 0.557f}, {0.98f, 0.612f, 0.694f}, {0.69f, 0.851f, 0.871f}, {0.831f, 0.929f, 0.682f}}},
    {"daybreak", {{0.984f, 0.612f, 0.404f}, {0.992f, 0.776f, 0.443f}, {0.965f, 0.51f, 0.553f}, {0.682f, 0.557f, 0.808f}}},
    {"prism", {{0.376f, 0.647f, 0.949f}, {0.345f, 0.847f, 0.612f}, {0.965f, 0.792f, 0.318f}, {0.949f, 0.408f, 0.471f}}},
    {"peacock", {{0.071f, 0.612f, 0.694f}, {0.176f, 0.451f, 0.804f}, {0.561f, 0.357f, 0.812f}, {0.965f, 0.737f, 0.286f}}},
    {"spectral", {{0.22f, 0.831f, 0.851f}, {0.38f, 0.769f, 0.482f}, {0.612f, 0.42f, 0.918f}, {0.275f, 0.475f, 0.949f}}},
    {"mercury", {{0.612f, 0.682f, 0.769f}, {0.776f, 0.831f, 0.89f}, {0.918f, 0.945f, 0.973f}, {0.408f, 0.471f, 0.561f}}},
    {"verdigris", {{0.235f, 0.62f, 0.561f}, {0.38f, 0.769f, 0.671f}, {0.831f, 0.737f, 0.451f}, {0.137f, 0.404f, 0.404f}}},
    {"neon", {{0.071f, 0.953f, 0.831f}, {0.965f, 0.224f, 0.682f}, {0.682f, 0.969f, 0.235f}, {0.224f, 0.42f, 0.965f}}},
    {"dusk", {{0.42f, 0.475f, 0.671f}, {0.69f, 0.522f, 0.58f}, {0.871f, 0.667f, 0.498f}, {0.29f, 0.318f, 0.475f}}},
};

const char* PaletteOf(int genre) {
  switch (genre) {
  case 18: return "amethyst";
  case 14: return "bloom";
  case 15: return "wine";
  case 20: return "abyssal";
  case 21: return "rust";
  case 7: return "neon";
  case 17: return "witchlight";
  case 6: return "sodium";
  case 12: return "coral";
  case 51: return "fuchsia";
  case 10: return "verdigris";
  case 11: return "nocturne";
  case 1153: return "mercury";
  case 24: return "viridian";
  case 5: return "dusk";
  case 16: return "umbra";
  }
  return "midnight";
}

const SeersuckerPalette& Named(std::string_view name) {
  for (const SeersuckerPalette& p : kPalettes)
    if (name == p.name) return p;
  return kPalettes[0];
}

// FNV-1a: the same on every launch, and on the Mac.
uint64_t StableHash(std::string_view text) {
  uint64_t hash = 0xcbf29ce484222325;
  for (const unsigned char byte : text) hash = (hash ^ byte) * 0x00000100000001b3;
  return hash;
}

struct Shaders {
  gpu::ComPtr<ID3D11PixelShader> field, post;
  ID3D11Device* device = nullptr;
};
const Shaders& Compiled() {
  static Shaders s;
  if (s.device == gpu::Device()) return s;
  s = {};
  s.device = gpu::Device();
  s.device->CreatePixelShader(k_seersucker_field, sizeof k_seersucker_field, nullptr, &s.field);
  s.device->CreatePixelShader(k_seersucker_post, sizeof k_seersucker_post, nullptr, &s.post);
  return s;
}

// As the shaders' own buffers lay them out, with the gallery's settings.
struct Field {
  float palette[4][4];
  ImVec2 resolution;
  float time, pixelRatio;
  // The grid and waves at card size: the gallery sizes them from a whole screen, where they'd be too fine
  // to read on a card. A little of the gallery's hue wheel keeps the shimmer and lets the palette lead.
  float refScale = 0.7f, spacing = 12, dotSize = 0.6f, swell = 1.83f, wavelength = 100, waveSpeed = 1.06f, sources = 5, spread = 0.8f, fieldGlow = 0, glow = 1.35f,
        crisp = 0.85f, contrast = 2.2f, rotate = 90, rainbow = 0.1f, pad[2]{};
};
struct Post {
  ImVec2 resolution;
  float time, grain = 0.2f, grainSize = 1.6f, grainSpeed = 0, aberration = 0.003f, vignette = 1, exposure = 0.84f, contrast = 1.22f, saturation = 1.8f, bloom = 1.65f,
              bloomRadius = 3.5f, dither = 1.25f, pad[2]{};
};

} // namespace

std::span<const SeersuckerPalette> SeersuckerPalette::All() { return kPalettes; }

const SeersuckerPalette& SeersuckerPalette::For(const MusicGenre& genre) { return Named(PaletteOf(genre.id)); }

const SeersuckerPalette& SeersuckerPalette::ForGenre(const std::string& name) {
  const std::string key = text::Normalize(name);
  for (const MusicGenre& genre : MusicGenre::All()) {
    if (text::Normalize(genre.name) == key) return For(genre);
    for (size_t at = 0; at <= genre.name.size();) {
      const size_t end = std::min(genre.name.find('/', at), genre.name.size());
      if (end > at && text::Normalize(genre.name.substr(at, end - at)) == key) return For(genre);
      at = end + 1;
    }
    for (const std::string& alias : genre.aliases)
      if (text::Normalize(alias) == key) return For(genre);
  }
  return kPalettes[StableHash(key) % std::size(kPalettes)];
}

double SeersuckerPalette::Phase(std::string_view name) { return (double)(StableHash(name) % 997) * 0.73; }

ImU32 SeersuckerPalette::Lead() const { return ImGui::ColorConvertFloat4ToU32({colors[0].x, colors[0].y, colors[0].z, 1}); }

void Seersucker::Draw(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float scale, double now, bool still) {
  const int width = (int)std::round(max.x - min.x), height = (int)std::round(max.y - min.y);
  if (width <= 0 || height <= 0 || !gpu::Device()) return;
  const bool resized = shown_.width != width || shown_.height != height;
  if (resized) {
    field_ = gpu::MakeTexture(width, height, DXGI_FORMAT_R8G8B8A8_UNORM, gpu::Draw);
    shown_ = gpu::MakeTexture(width, height, DXGI_FORMAT_R8G8B8A8_UNORM, gpu::Draw);
    if (!field_ || !shown_) return;
  }
  if (resized || (!still && now - last_ >= 1.0 / kFramesPerSecond - 0.002)) {
    if (!still && last_ >= 0) clock_ += std::min(now - last_, 0.1);
    last_ = now;
    Render(scale);
  }
  if (still) last_ = -1;
  dl->AddImageRounded(shown_.Id(), min, max, {0, 0}, {1, 1}, IM_COL32_WHITE, rounding);
}

void Seersucker::Render(float scale) {
  Field field{};
  for (int i = 0; i < 4; ++i) {
    const Vec3 c = palette_->colors[i];
    const float color[4] = {c.x, c.y, c.z, 1};
    std::copy(std::begin(color), std::end(color), field.palette[i]);
  }
  field.resolution = {(float)shown_.width, (float)shown_.height};
  field.time = (float)std::fmod(clock_, 3600);
  field.pixelRatio = scale;
  Post post{};
  post.resolution = field.resolution;
  post.time = field.time;
  post.bloomRadius *= scale;
  post.grainSize *= scale;
  gpu::DrawPassInto(field_, Compiled().field.Get(), fieldConstants_.Set(field), nullptr);
  gpu::DrawPassInto(shown_, Compiled().post.Get(), postConstants_.Set(post), field_.view.Get());
}

} // namespace som
