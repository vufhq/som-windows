#pragma once
#include <span>
#include <string>
#include <string_view>
#include "gpu.h"
#include "smoke.h"

// The genre cards' moving backdrop: shader.gallery's "seersucker" dot field in one palette. The shaders are
// in shaders/seersucker.hlsl.
namespace som {

struct MusicGenre;

struct SeersuckerPalette {
  const char* name;
  Vec3 colors[4]; // sRGB, 0...1

  static std::span<const SeersuckerPalette> All();
  // Its Explore card's: a different one for every genre.
  static const SeersuckerPalette& For(const MusicGenre& genre);
  // For a genre on the music server: the one its Apple Music genre has when the name is one of those
  // ("Hip Hop" is Hip-Hop/Rap's), otherwise one picked by the name, the same every time.
  static const SeersuckerPalette& ForGenre(const std::string& name);
  // Where a card's waves start, from its name, so neighbours don't move in step.
  static double Phase(std::string_view name);
  ImU32 Lead() const; // its first colour, for tinting the genre's own page
};

// One card's field.
class Seersucker {
public:
  static constexpr double kFramesPerSecond = 30; // its slow waves don't need more
  Seersucker(const SeersuckerPalette& palette, double phase) : palette_(&palette), clock_(phase) {}
  void Draw(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float scale, double now, bool still);

private:
  void Render(float scale);
  const SeersuckerPalette* palette_;
  double clock_; // seconds of animation shown so far; it only advances while the card is moving
  double last_ = -1;
  gpu::Texture field_, shown_;
  gpu::Constants fieldConstants_, postConstants_;
};

} // namespace som
