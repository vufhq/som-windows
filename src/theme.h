#pragma once
#include <string_view>
#include "imgui.h"
#include "som_tokens.h"

// som's look on Windows. Every value comes from the design tokens (design/tokens.json, generated
// into som_tokens.h by design/build.mjs), shared with som for Mac and the phone app: near-black
// grounds, one white ink at measured opacities, violet only as atmosphere.
namespace theme {

namespace tk = som::tokens;

constexpr ImU32 Rgb(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
constexpr float AlphaOf(ImU32 col) { return ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f; }

inline constexpr ImU32 kBg = tk::color::kBg;
inline constexpr ImU32 kSurface = tk::color::kSurface1;
inline constexpr ImU32 kSurface2 = tk::color::kSurface2;
inline constexpr ImU32 kSurface3 = tk::color::kSurface3;
inline constexpr ImU32 kSurface4 = tk::color::kSurface4;
inline constexpr ImU32 kOnInk = tk::color::kInkOn;

// White ink at `a` opacity.
inline ImU32 Ink(float a) { return IM_COL32(255, 255, 255, (int)(a * 255.0f + 0.5f)); }

// The ink steps, as opacities so they can be faded and mixed. Text never goes below kTertiary.
namespace ink {
inline constexpr float kFull = 1.0f;
inline constexpr float kSecondary = AlphaOf(tk::color::kInkSecondary); // artist, meta, resting nav
inline constexpr float kTertiary = AlphaOf(tk::color::kInkTertiary);   // footnotes, column heads
inline constexpr float kLine = AlphaOf(tk::color::kLine);              // control outlines
inline constexpr float kHairline = AlphaOf(tk::color::kLineSubtle);    // region dividers
inline constexpr float kTrack = AlphaOf(tk::color::kTrack);            // progress and volume tracks
inline constexpr float kHover = AlphaOf(tk::color::kFillHover);        // row and nav hover
inline constexpr float kPress = AlphaOf(tk::color::kFillPress);        // pressed, selected hover
inline constexpr float kDisabled = 0.22f;                              // glyphs of controls that can't act
} // namespace ink

// The listener's accent, white unless changed in Settings: the current song, likes, controls and
// highlights. The choices and their ids are som for Mac's (Appearance.swift in som-ios).
struct AccentChoice {
  const char* id;    // as saved in settings.ini
  const char* title;
  ImU32 color;
  ImU32 on;          // legible glyphs and labels on a fill of `color`
};
inline constexpr AccentChoice kAccents[] = {
  {"white", "White", tk::color::kInk, tk::color::kInkOn},
  {"red", "Red", tk::color::kAccentRed, tk::color::kInk},
  {"orange", "Orange", tk::color::kAccentOrange, tk::color::kInkOn},
  {"yellow", "Yellow", tk::color::kAccentYellow, tk::color::kInkOn},
  {"green", "Green", tk::color::kAccentGreen, tk::color::kInkOn},
  {"blue", "Blue", tk::color::kAccentBlue, tk::color::kInk},
  {"purple", "Purple", tk::color::kAccentPurple, tk::color::kInk},
  {"pink", "Pink", tk::color::kAccentPink, tk::color::kInk},
};
inline const AccentChoice* accent = &kAccents[0];

// Chooses an accent by id; an unknown id (a hand-edited settings file) falls back to white.
inline void SetAccent(std::string_view id) {
  accent = &kAccents[0];
  for (const AccentChoice& choice : kAccents)
    if (id == choice.id) accent = &choice;
}

// The accent at `a` opacity, and the colour that sits on a fill of it.
inline ImU32 Accent(float a = 1.0f) {
  return (accent->color & ~IM_COL32_A_MASK) | ((ImU32)(a * 255.0f + 0.5f) << IM_COL32_A_SHIFT);
}
inline ImU32 OnAccent() { return accent->on; }

} // namespace theme
