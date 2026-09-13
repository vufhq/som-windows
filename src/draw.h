#pragma once
#include "imgui.h"

// Vector drawing for som: icons, the mark, the orbital cover art and type details, all drawn with
// ImDrawList so they stay sharp at any DPI. Shapes follow the website's SVGs and CSS.
namespace som::draw {

enum class Icon {
  Play, Pause, Previous, Next, Shuffle, Repeat, RepeatOne, Heart, HeartFilled, Volume, VolumeMuted,
  Home, Discover, Library, Search, Asterisk, ArrowUpRight, ChevronLeft, ChevronRight, Queue,
  WinMinimize, WinMaximize, WinRestore, WinClose,
};

void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 col);

// The som mark (a fluid "s" with a detached drop), centred, `height` tall.
void Logo(ImDrawList* dl, ImVec2 center, float height, ImU32 col);

struct CoverText {
  ImFont* caption;
  ImFont* title;
  const char* artist;
  const char* trackTitle;
  int number;
};

// Original geometric album art: silver orbits on black, tinted per track as on the website.
// `time` < 0 holds the orbits still; otherwise they float. `text` adds the printed details.
void Cover(ImDrawList* dl, ImVec2 min, float size, int index, float rounding, float time, const CoverText* text = nullptr);

// Animated level bars, left edge at `left`, vertically centred on left.y.
void Waveform(ImDrawList* dl, ImVec2 left, float height, float barWidth, float gap, int bars, float time, bool playing, ImU32 col);

float TextWidth(ImFont* font, float size, const char* text);
float TrackedWidth(ImFont* font, float size, const char* text, float tracking);
void TextTracked(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float tracking);
void TextEllipsis(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float maxWidth);

ImU32 WithAlpha(ImU32 col, float alpha);
ImU32 Mix(ImU32 a, ImU32 b, float t);

} // namespace som::draw
