#define IMGUI_DEFINE_MATH_OPERATORS
#include "draw.h"
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <string>
#include <vector>
#include "theme.h"

namespace som::draw {
namespace {

constexpr float kPi = 3.14159265358979f;

// Map a point on a square design grid (the website's SVG viewBoxes) into a `size` box.
struct Grid {
  ImVec2 c;
  float size, units;
  ImVec2 operator()(float x, float y) const { const float k = size / units; return {c.x + (x - units / 2) * k, c.y + (y - units / 2) * k}; }
  float k() const { return size / units; }
};

void HeartPath(ImDrawList* dl, ImVec2 c, float size) {
  // The website's heart: M10 17 3 10C-1 5 5 1 10 6c5-5 11-1 7 4z (20-unit grid).
  const Grid p{c + ImVec2(0, size * 0.03f), size, 20};
  dl->PathLineTo(p(10, 17));
  dl->PathLineTo(p(3, 10));
  dl->PathBezierCubicCurveTo(p(-1, 5), p(5, 1), p(10, 6));
  dl->PathBezierCubicCurveTo(p(15, 1), p(21, 5), p(17, 10));
}

// The mark from the website's Logo.tsx, in its viewBox (290 150 740 970): a start point then
// cubic segments of six numbers each.
constexpr float kMarkS[] = {
  368, 455,
  368, 300, 600, 165, 760, 165,   880, 165, 980, 240, 980, 335,   980, 420, 910, 477, 810, 477,
  720, 477, 620, 413, 575, 415,   520, 417, 487, 450, 487, 495,   487, 570, 580, 610, 650, 640,
  800, 705, 945, 800, 945, 925,   945, 1040, 830, 1105, 685, 1105, 480, 1105, 303, 950, 303, 815,
  303, 740, 370, 688, 445, 688,   530, 688, 575, 740, 610, 800,   645, 860, 665, 905, 705, 905,
  740, 905, 765, 880, 765, 840,   765, 780, 720, 710, 640, 680,   520, 625, 368, 580, 368, 455,
};
constexpr float kMarkDrop[] = {
  860, 503,
  930, 503, 1015, 570, 1015, 660,  1015, 710, 990, 752, 955, 752,  930, 752, 905, 730, 880, 710,
  820, 660, 767, 625, 767, 570,    767, 530, 805, 503, 860, 503,
};

std::vector<ImVec2> Flatten(const float* d, size_t count) {
  std::vector<ImVec2> out;
  ImVec2 cur{d[0], d[1]};
  out.push_back(cur);
  for (size_t s = 2; s + 6 <= count; s += 6) {
    const ImVec2 p1{d[s], d[s + 1]}, p2{d[s + 2], d[s + 3]}, p3{d[s + 4], d[s + 5]};
    for (int k = 1; k <= 18; ++k) {
      const float t = k / 18.0f, u = 1 - t;
      out.push_back(cur * (u * u * u) + p1 * (3 * u * u * t) + p2 * (3 * u * t * t) + p3 * (t * t * t));
    }
    cur = p3;
  }
  if (out.size() > 1 && out.back().x == out.front().x && out.back().y == out.front().y) out.pop_back();
  return out;
}

struct Palette { ImU32 bg, glow, ring1, ring2, ring3, text; };

// The website tints covers 2-4 with CSS filters (sepia .25, hue-rotate 130deg, sepia .5).
const Palette kPalettes[4] = {
  {theme::Rgb(17, 19, 16), theme::Rgb(38, 40, 36), theme::Rgb(167, 169, 160), theme::Rgb(185, 186, 178), theme::Rgb(119, 123, 112), theme::Rgb(209, 210, 198)},
  {theme::Rgb(20, 19, 15), theme::Rgb(42, 39, 32), theme::Rgb(178, 170, 148), theme::Rgb(194, 187, 167), theme::Rgb(129, 122, 104), theme::Rgb(215, 209, 191)},
  {theme::Rgb(16, 16, 21), theme::Rgb(36, 34, 43), theme::Rgb(163, 160, 177), theme::Rgb(181, 178, 193), theme::Rgb(116, 112, 133), theme::Rgb(205, 203, 217)},
  {theme::Rgb(23, 20, 14), theme::Rgb(46, 41, 31), theme::Rgb(185, 169, 137), theme::Rgb(200, 186, 157), theme::Rgb(136, 123, 97), theme::Rgb(221, 211, 187)},
};

const char* NextChar(const char* c) {
  ++c;
  while ((*c & 0xC0) == 0x80) ++c;
  return c;
}

std::string Upper(const char* s) { std::string o(s); for (char& c : o) c = (char)std::toupper((unsigned char)c); return o; }
std::string Lower(const char* s) { std::string o(s); for (char& c : o) c = (char)std::tolower((unsigned char)c); return o; }

} // namespace

ImU32 WithAlpha(ImU32 col, float alpha) {
  const ImU32 a = (ImU32)std::clamp(alpha * ((col >> IM_COL32_A_SHIFT) & 0xFF), 0.0f, 255.0f);
  return (col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
}

ImU32 Mix(ImU32 a, ImU32 b, float t) {
  const ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
  return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
}

void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float size, ImU32 col) {
  const Grid g{c, size, 24};
  const float stroke = std::max(1.0f, size * 0.07f);
  switch (icon) {
    case Icon::Play:
      dl->AddTriangleFilled(g(8, 4.5f), g(20.5f, 12), g(8, 19.5f), col);
      break;
    case Icon::Pause:
      dl->AddRectFilled(g(6, 5), g(10, 19), col, g.k());
      dl->AddRectFilled(g(14, 5), g(18, 19), col, g.k());
      break;
    case Icon::Previous:
      dl->AddRectFilled(g(5, 5), g(7, 19), col, g.k() * 0.5f);
      dl->AddTriangleFilled(g(19, 5), g(19, 19), g(8, 12), col);
      break;
    case Icon::Next:
      dl->AddRectFilled(g(17, 5), g(19, 19), col, g.k() * 0.5f);
      dl->AddTriangleFilled(g(5, 5), g(16, 12), g(5, 19), col);
      break;
    case Icon::Shuffle:
      dl->PathLineTo(g(3, 7)); dl->PathLineTo(g(7, 7));
      dl->PathBezierCubicCurveTo(g(12, 7), g(12, 17), g(17, 17)); dl->PathLineTo(g(20.5f, 17));
      dl->PathStroke(col, stroke, 0);
      dl->PathLineTo(g(3, 17)); dl->PathLineTo(g(7, 17));
      dl->PathBezierCubicCurveTo(g(12, 17), g(12, 7), g(17, 7)); dl->PathLineTo(g(20.5f, 7));
      dl->PathStroke(col, stroke, 0);
      dl->AddTriangleFilled(g(18, 4), g(21.5f, 7), g(18, 10), col);
      dl->AddTriangleFilled(g(18, 14), g(21.5f, 17), g(18, 20), col);
      break;
    case Icon::Repeat:
    case Icon::RepeatOne:
      dl->PathLineTo(g(4, 13));
      dl->PathArcTo(g(8, 9), 4 * g.k(), kPi, kPi * 1.5f);
      dl->PathLineTo(g(18, 5));
      dl->PathStroke(col, stroke, 0);
      dl->AddTriangleFilled(g(17, 2), g(20.5f, 5), g(17, 8), col);
      dl->PathLineTo(g(20, 11));
      dl->PathArcTo(g(16, 15), 4 * g.k(), 0, kPi * 0.5f);
      dl->PathLineTo(g(6, 19));
      dl->PathStroke(col, stroke, 0);
      dl->AddTriangleFilled(g(7, 16), g(3.5f, 19), g(7, 22), col);
      if (icon == Icon::RepeatOne) {
        dl->AddLine(g(12, 9.5f), g(12, 14.5f), col, stroke);
        dl->AddLine(g(10.6f, 10.6f), g(12, 9.5f), col, stroke);
      }
      break;
    case Icon::Heart:
      HeartPath(dl, c, size);
      dl->PathStroke(col, std::max(1.0f, size * 0.062f), ImDrawFlags_Closed);
      break;
    case Icon::HeartFilled:
      HeartPath(dl, c, size);
      dl->PathFillConcave(col);
      break;
    case Icon::Volume:
    case Icon::VolumeMuted: {
      const ImVec2 body[] = {g(3, 9), g(7, 9), g(12, 4.5f), g(12, 19.5f), g(7, 15), g(3, 15)};
      dl->AddConcavePolyFilled(body, 6, col);
      if (icon == Icon::Volume) {
        dl->PathArcTo(g(12, 12), 4 * g.k(), -kPi / 4, kPi / 4); dl->PathStroke(col, stroke, 0);
        dl->PathArcTo(g(12, 12), 7.5f * g.k(), -kPi / 3.2f, kPi / 3.2f); dl->PathStroke(col, stroke, 0);
      } else {
        dl->AddLine(g(15.5f, 9), g(21.5f, 15), col, stroke);
        dl->AddLine(g(21.5f, 9), g(15.5f, 15), col, stroke);
      }
      break;
    }
    // Navigation icons come in outline (resting) and filled (selected) pairs, as in the reference.
    case Icon::Home:
    case Icon::HomeFilled: {
      const ImVec2 pts[] = {g(4, 10.2f), g(12, 3.8f), g(20, 10.2f), g(20, 20), g(14.6f, 20), g(14.6f, 14.4f),
                            g(9.4f, 14.4f), g(9.4f, 20), g(4, 20)};
      if (icon == Icon::HomeFilled) dl->AddConcavePolyFilled(pts, 9, col);
      dl->AddPolyline(pts, 9, col, stroke, ImDrawFlags_Closed);
      break;
    }
    case Icon::Discover:
    case Icon::DiscoverFilled: {
      dl->AddCircle(g(12, 12), 8.8f * g.k(), col, 0, stroke);
      const ImVec2 needle[] = {g(15.9f, 8.1f), g(13.4f, 13.4f), g(8.1f, 15.9f), g(10.6f, 10.6f)};
      if (icon == Icon::DiscoverFilled) dl->AddConvexPolyFilled(needle, 4, col);
      dl->AddPolyline(needle, 4, col, stroke, ImDrawFlags_Closed);
      break;
    }
    case Icon::Library:
    case Icon::LibraryFilled: {
      const ImVec2 pts[] = {g(6.5f, 3.8f), g(17.5f, 3.8f), g(17.5f, 20.4f), g(12, 16.3f), g(6.5f, 20.4f)};
      if (icon == Icon::LibraryFilled) dl->AddConcavePolyFilled(pts, 5, col);
      dl->AddPolyline(pts, 5, col, stroke, ImDrawFlags_Closed);
      break;
    }
    case Icon::Artists:
    case Icon::ArtistsFilled: {
      const bool fill = icon == Icon::ArtistsFilled;
      // The listener in front, a second figure behind them to the right.
      if (fill) dl->AddCircleFilled(g(9.5f, 8.2f), 3.6f * g.k(), col, 24);
      else dl->AddCircle(g(9.5f, 8.2f), 3.6f * g.k(), col, 24, stroke);
      dl->PathArcTo(g(9.5f, 20.4f), 6.4f * g.k(), kPi, 2 * kPi, 20);
      if (fill) dl->PathFillConvex(col);
      else dl->PathStroke(col, stroke, 0);
      dl->AddCircle(g(16.9f, 8.8f), 2.8f * g.k(), col, 20, stroke);
      dl->PathArcTo(g(16.9f, 19.8f), 5.0f * g.k(), kPi * 1.58f, 2 * kPi, 12);
      dl->PathStroke(col, stroke, 0);
      break;
    }
    case Icon::Search: {
      const Grid h{c, size, 20};
      const float w = std::max(1.0f, size * 0.07f);
      dl->AddCircle(h(9, 9), 5.5f * h.k(), col, 0, w);
      dl->AddLine(h(13.2f, 13.2f), h(17, 17), col, w);
      break;
    }
    case Icon::Settings: {
      // A gear: eight teeth around a hub.
      ImVec2 pts[32];
      for (int k = 0; k < 8; ++k) {
        const float a = k * kPi / 4;
        const float da[] = {-0.29f, -0.16f, 0.16f, 0.29f};
        const float r[] = {7.0f, 9.4f, 9.4f, 7.0f};
        for (int j = 0; j < 4; ++j) pts[k * 4 + j] = g(12 + std::cos(a + da[j]) * r[j], 12 + std::sin(a + da[j]) * r[j]);
      }
      dl->AddPolyline(pts, 32, col, stroke, ImDrawFlags_Closed);
      dl->AddCircle(g(12, 12), 3.0f * g.k(), col, 16, stroke);
      break;
    }
    case Icon::LogOut: {
      const ImVec2 door[] = {g(10.5f, 4), g(5, 4), g(5, 20), g(10.5f, 20)};
      dl->AddPolyline(door, 4, col, stroke, 0);
      dl->AddLine(g(9.5f, 12), g(20, 12), col, stroke);
      const ImVec2 head[] = {g(16.2f, 8.2f), g(20, 12), g(16.2f, 15.8f)};
      dl->AddPolyline(head, 3, col, stroke, 0);
      break;
    }
    case Icon::History: {
      // A clock face drawn as a counter-clockwise arrow.
      const float start = kPi * 1.08f, r = 8.4f;
      dl->PathArcTo(g(12, 12), r * g.k(), start, start + kPi * 1.68f, 28);
      dl->PathStroke(col, stroke, 0);
      const ImVec2 tip = g(12 + std::cos(start) * r, 12 + std::sin(start) * r);
      const ImVec2 dir{std::sin(start), -std::cos(start)}, perp{-dir.y, dir.x};
      const float k = g.k();
      dl->AddTriangleFilled(tip + dir * (2.6f * k), tip - dir * (0.8f * k) + perp * (2.4f * k), tip - dir * (0.8f * k) - perp * (2.4f * k), col);
      const ImVec2 hands[] = {g(12, 7.6f), g(12, 12), g(15, 13.8f)};
      dl->AddPolyline(hands, 3, col, stroke, 0);
      break;
    }
    case Icon::Disc:
      dl->AddCircle(g(12, 12), 8.8f * g.k(), col, 0, stroke);
      dl->AddCircle(g(12, 12), 2.6f * g.k(), col, 16, stroke);
      break;
    case Icon::Sliders: {
      const float knobs[] = {15.0f, 8.5f, 13.0f};
      for (int i = 0; i < 3; ++i) {
        const float y = 7.0f + i * 5.0f, x = knobs[i], r = 2.1f;
        dl->AddLine(g(4, y), g(x - r, y), col, stroke);
        dl->AddLine(g(x + r, y), g(20, y), col, stroke);
        dl->AddCircle(g(x, y), r * g.k(), col, 12, stroke);
      }
      break;
    }
    case Icon::Asterisk:
      for (int k = 0; k < 4; ++k) {
        const float a = k * kPi / 4, r = size * 0.42f;
        const ImVec2 d{std::cos(a) * r, std::sin(a) * r};
        dl->AddLine(c - d, c + d, col, std::max(1.0f, size * 0.09f));
      }
      break;
    case Icon::ArrowUpRight:
      dl->AddLine(g(7, 17), g(17, 7), col, stroke);
      dl->AddLine(g(9, 7), g(17, 7), col, stroke);
      dl->AddLine(g(17, 7), g(17, 15), col, stroke);
      break;
    case Icon::ChevronLeft:
    case Icon::ChevronRight: {
      const bool left = icon == Icon::ChevronLeft;
      const ImVec2 pts[] = {g(left ? 15.0f : 9.0f, 5), g(left ? 8.0f : 16.0f, 12), g(left ? 15.0f : 9.0f, 19)};
      dl->AddPolyline(pts, 3, col, stroke * 1.15f, 0);
      break;
    }
    case Icon::ChevronDown: {
      const ImVec2 pts[] = {g(5, 9), g(12, 16), g(19, 9)};
      dl->AddPolyline(pts, 3, col, stroke * 1.15f, 0);
      break;
    }
    case Icon::Lyrics: {
      // A speech bubble holding a quotation mark.
      const ImVec2 bubble[] = {g(5, 4), g(19, 4), g(21, 6), g(21, 15), g(19, 17), g(11, 17), g(6.5f, 21),
                               g(6.5f, 17), g(5, 17), g(3, 15), g(3, 6)};
      dl->AddPolyline(bubble, 11, col, stroke, ImDrawFlags_Closed);
      for (float x : {9.5f, 14.5f}) {
        dl->AddCircleFilled(g(x, 9.5f), 1.6f * g.k(), col, 12);
        dl->AddLine(g(x + 1.5f, 9.6f), g(x - 0.6f, 13), col, stroke);
      }
      break;
    }
    case Icon::Ellipsis:
      for (float x : {6.0f, 12.0f, 18.0f}) dl->AddCircleFilled(g(x, 12), 1.7f * g.k(), col, 12);
      break;
    case Icon::EllipsisVertical:
      for (float y : {5.5f, 12.0f, 18.5f}) dl->AddCircleFilled(g(12, y), 1.75f * g.k(), col, 12);
      break;
    case Icon::Expand:
    case Icon::Contract: {
      // Four corner brackets, pointing out of the box (expand) or into it (contract).
      const bool out = icon == Icon::Expand;
      const float a = out ? 4.0f : 9.0f, b = out ? 9.0f : 4.0f;
      for (int k = 0; k < 4; ++k) {
        const float sx = k & 1 ? -1.0f : 1.0f, sy = k & 2 ? -1.0f : 1.0f;
        const auto at = [&](float x, float y) { return g(12 + sx * (x - 12), 12 + sy * (y - 12)); };
        const ImVec2 pts[] = {at(a, b), at(a, a), at(b, a)};
        dl->AddPolyline(pts, 3, col, stroke, 0);
      }
      break;
    }
    case Icon::Queue:
      dl->AddLine(g(4, 7), g(16, 7), col, stroke);
      dl->AddLine(g(4, 12), g(16, 12), col, stroke);
      dl->AddLine(g(4, 17), g(11, 17), col, stroke);
      dl->AddTriangleFilled(g(15, 14), g(21, 17.5f), g(15, 21), col);
      break;
    // Window controls are drawn as crisp 1px glyphs, `size` pixels square.
    case Icon::WinMinimize: {
      const float y = std::floor(c.y) + 0.5f;
      dl->AddLine({c.x - size / 2, y}, {c.x + size / 2, y}, col, 1.0f);
      break;
    }
    case Icon::WinMaximize: {
      const ImVec2 a{std::floor(c.x - size / 2) + 0.5f, std::floor(c.y - size / 2) + 0.5f};
      dl->AddRect(a, a + ImVec2(size, size), col, size * 0.12f, 1.0f, 0);
      break;
    }
    case Icon::WinRestore: {
      const float s = size * 0.8f, o = size * 0.2f;
      const ImVec2 a{std::floor(c.x - size / 2) + 0.5f, std::floor(c.y - size / 2 + o) + 0.5f};
      dl->AddRect(a, a + ImVec2(s, s), col, s * 0.12f, 1.0f, 0);
      dl->PathLineTo(a + ImVec2(o, 0)); dl->PathLineTo(a + ImVec2(o, -o)); dl->PathLineTo(a + ImVec2(size, -o));
      dl->PathLineTo(a + ImVec2(size, s - o)); dl->PathLineTo(a + ImVec2(s, s - o));
      dl->PathStroke(col, 1.0f, 0);
      break;
    }
    case Icon::WinClose: {
      const float h = size / 2;
      dl->AddLine({c.x - h, c.y - h}, {c.x + h, c.y + h}, col, 1.0f);
      dl->AddLine({c.x + h, c.y - h}, {c.x - h, c.y + h}, col, 1.0f);
      break;
    }
  }
}

void Logo(ImDrawList* dl, ImVec2 center, float height, ImU32 col) {
  static const std::vector<ImVec2> s = Flatten(kMarkS, std::size(kMarkS));
  static const std::vector<ImVec2> drop = Flatten(kMarkDrop, std::size(kMarkDrop));
  const float k = height / 970.0f;
  const ImVec2 origin = center - ImVec2(740 * k / 2, 970 * k / 2);
  std::vector<ImVec2> pts;
  for (const auto* shape : {&s, &drop}) {
    pts.clear();
    for (const ImVec2& p : *shape) pts.push_back(origin + ImVec2((p.x - 290) * k, (p.y - 150) * k));
    dl->AddConcavePolyFilled(pts.data(), (int)pts.size(), col);
  }
}

void Cover(ImDrawList* dl, ImVec2 p, float s, int index, float rounding, float time, const CoverText* text) {
  const Palette& pal = kPalettes[index & 3];
  const ImVec2 q = p + ImVec2(s, s);
  const bool mini = s < 64;

  dl->AddRectFilled(p, q, pal.bg, rounding);
  dl->PushClipRect(p, q, true);
  // radial-gradient(ellipse at 70% 70%, ...): a soft glow, kept clear of the rounded corners.
  const ImVec2 glow = p + ImVec2(s * 0.7f, s * 0.7f);
  for (int k = 0; k < 5; ++k) dl->AddCircleFilled(glow, s * (0.30f - k * 0.05f), WithAlpha(pal.glow, 0.28f), 48);

  // .orbit geometry from the site's CSS (a 260px cover): three rotated elliptical rings.
  struct Ring { float cx, rx, offset, thickness; ImU32 col; float period, delay; };
  const Ring rings[] = {
    {0.505f, 0.325f, 23 / 260.0f, 12 / 260.0f, pal.ring3, 8.0f, -4.5f}, // orbit-three sits behind
    {0.510f, 0.360f, 0.0f, 16 / 260.0f, pal.ring1, 6.0f, 0.0f},
    {0.510f, 0.320f, -22 / 260.0f, 11 / 260.0f, pal.ring2, 7.0f, -2.2f},
  };
  const float rot = -44.0f * kPi / 180.0f;
  const ImVec2 axis{-std::sin(rot), std::cos(rot)}; // translateY after rotate(-44deg)
  const float amp = mini ? s * 1.5f / 39 : s * 7 / 260;
  for (const Ring& r : rings) {
    const float t = mini ? s * 3 / 39 : s * r.thickness;
    const float offset = mini ? (r.offset > 0 ? 3.0f : r.offset < 0 ? -3.0f : 0.0f) / 39 * s : r.offset * s;
    float bob = 0;
    if (time >= 0) bob = -amp * (1 - std::cos((time + r.delay) / r.period * 2 * kPi)) / 2;
    const ImVec2 c = p + ImVec2(s * r.cx, s * 0.515f) + axis * offset + ImVec2(0, bob);
    const ImVec2 rad{s * r.rx - t / 2, s * 0.185f - t / 2};
    dl->AddEllipse(c + ImVec2(t * 0.15f, t * 0.35f), rad + ImVec2(t * 0.2f, t * 0.2f), IM_COL32(0, 0, 0, 120), rot, 0, t * 0.7f);
    dl->AddEllipse(c, rad, r.col, rot, 0, t);
    dl->AddEllipse(c - ImVec2(t * 0.06f, t * 0.12f), rad - ImVec2(t * 0.3f, t * 0.3f), IM_COL32(255, 255, 255, 80), rot, 0, t * 0.26f);
    dl->AddEllipse(c + ImVec2(t * 0.06f, t * 0.12f), rad + ImVec2(t * 0.32f, t * 0.32f), IM_COL32(0, 0, 0, 100), rot, 0, t * 0.22f);
  }

  if (text && !mini) {
    const float m = s * 15 / 260;
    const float cap = std::max(7.0f, s * 0.031f);
    const std::string artist = Upper(text->artist);
    TextTracked(dl, text->caption, cap, p + ImVec2(m, s * 14 / 260), pal.text, artist.c_str(), cap * 0.15f);
    char vol[16];
    snprintf(vol, sizeof vol, "VOL. 00%d", text->number);
    TextTracked(dl, text->caption, cap, {q.x - m - TrackedWidth(text->caption, cap, vol, cap * 0.15f), p.y + s * 14 / 260}, pal.text, vol, cap * 0.15f);

    const std::string title = Lower(text->trackTitle);
    const float size = std::min(s * 0.135f, 44.0f);
    const float wrap = s - 2 * m;
    const ImVec2 ts = text->title->CalcTextSizeA(size, FLT_MAX, wrap, title.c_str());
    dl->AddText(text->title, size, {p.x + m, q.y - s * 29 / 260 - ts.y}, pal.text, title.c_str(), nullptr, wrap);

    const float small = cap * 0.85f;
    TextTracked(dl, text->caption, small, {p.x + m, q.y - s * 13 / 260 - small}, pal.text, "TRANSMISSIONS AFTER DARK", small * 0.15f);
    DrawIcon(dl, Icon::ArrowUpRight, {q.x - m - small * 0.6f, q.y - s * 13 / 260 - small * 0.5f}, small * 1.6f, pal.text);
  }
  dl->PopClipRect();
  dl->AddRect(p, q, IM_COL32(255, 255, 255, 16), rounding);
}

void Waveform(ImDrawList* dl, ImVec2 left, float height, float barWidth, float gap, int bars, float time, bool playing, ImU32 col) {
  for (int i = 0; i < bars; ++i) {
    // The demo varies both the resting bar heights and the animation period per bar.
    const float baseHeight = height * (8 + (i * 7) % 19) / 26.0f;
    const float period = 0.8f + (i % 4) * 0.23f;
    float scale = 0.35f;
    if (playing) scale = 0.35f + 0.65f * (1 - std::cos((time + i * 0.17f) * 2 * kPi / period)) / 2;
    const float h = std::max(barWidth, baseHeight * scale);
    const float x = left.x + i * (barWidth + gap);
    dl->AddRectFilled({x, left.y - h / 2}, {x + barWidth, left.y + h / 2}, col, barWidth / 2);
  }
}

float TextWidth(ImFont* font, float size, const char* text) {
  return font->CalcTextSizeA(size, FLT_MAX, 0, text).x;
}

float TrackedWidth(ImFont* font, float size, const char* text, float tracking) {
  float w = 0;
  int n = 0;
  for (const char* c = text; *c; c = NextChar(c), ++n) w += font->CalcTextSizeA(size, FLT_MAX, 0, c, NextChar(c)).x;
  return w + tracking * std::max(0, n - 1);
}

void TextTracked(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float tracking) {
  for (const char* c = text; *c; c = NextChar(c)) {
    const char* next = NextChar(c);
    dl->AddText(font, size, pos, col, c, next);
    pos.x += font->CalcTextSizeA(size, FLT_MAX, 0, c, next).x + tracking;
  }
}

void TextEllipsis(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float maxWidth) {
  if (TextWidth(font, size, text) <= maxWidth) { dl->AddText(font, size, pos, col, text); return; }
  static const char kEllipsis[] = "\xE2\x80\xA6";
  const float ew = TextWidth(font, size, kEllipsis);
  std::string s(text);
  while (!s.empty()) {
    size_t cut = s.size() - 1;
    while (cut > 0 && (s[cut] & 0xC0) == 0x80) --cut;
    s.resize(cut);
    if (TextWidth(font, size, s.c_str()) + ew <= maxWidth) break;
  }
  while (!s.empty() && s.back() == ' ') s.pop_back();
  s += kEllipsis;
  dl->AddText(font, size, pos, col, s.c_str());
}

std::string Thousands(long long n) {
  std::string digits = std::to_string(n < 0 ? -n : n), out;
  for (size_t i = 0; i < digits.size(); ++i) {
    if (i && (digits.size() - i) % 3 == 0) out += ',';
    out += digits[i];
  }
  return n < 0 ? "-" + out : out;
}

// --- Aurora --------------------------------------------------------------------------------------
// The violet light of som's artwork. A ribbon is a mesh along a cubic curve: across its width the
// light rises from nothing at the edges to the violet core, with a thin bright crest off-centre
// where the fold catches the light; along its length it fades in and out. Over the near-black
// canvas, layered ribbons read as smoke.

void DrawRibbon(ImDrawList* dl, ImVec2 min, ImVec2 max, const Ribbon& rb, float alpha) {
  if (alpha <= 0.002f) return;
  namespace c = som::tokens::color;
  const ImVec4 deep = ImGui::ColorConvertU32ToFloat4(c::kVioletDeep);
  const ImVec4 core = ImGui::ColorConvertU32ToFloat4(c::kViolet);
  const ImVec4 crest = ImGui::ColorConvertU32ToFloat4(c::kVioletBright);
  const ImVec2 box = max - min;
  const auto at = [&](ImVec2 p) { return ImVec2(min.x + p.x * box.x, min.y + p.y * box.y); };
  const ImVec2 p0 = at(rb.p0), p1 = at(rb.p1), p2 = at(rb.p2), p3 = at(rb.p3);

  constexpr int kAlong = 64, kAcross = 11;
  const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
  dl->PrimReserve((kAlong - 1) * (kAcross - 1) * 6, kAlong * kAcross);
  const unsigned base = dl->_VtxCurrentIdx;
  for (int i = 0; i < kAlong; ++i) {
    const float t = i / (float)(kAlong - 1), u = 1 - t;
    const ImVec2 p = p0 * (u * u * u) + p1 * (3 * u * u * t) + p2 * (3 * u * t * t) + p3 * (t * t * t);
    ImVec2 d = (p1 - p0) * (3 * u * u) + (p2 - p1) * (6 * u * t) + (p3 - p2) * (3 * t * t);
    const float len = std::max(1e-3f, std::sqrt(d.x * d.x + d.y * d.y));
    const ImVec2 n{-d.y / len, d.x / len};
    const float half = rb.width * box.y * (0.35f + 0.65f * std::sin(kPi * t));
    const float ends = std::clamp(t / 0.2f, 0.0f, 1.0f) * std::clamp((1 - t) / 0.2f, 0.0f, 1.0f);
    const float fade = ends * ends * (3 - 2 * ends) * alpha * rb.strength;
    for (int j = 0; j < kAcross; ++j) {
      const float s = -1 + 2 * j / (float)(kAcross - 1);
      const float body = (1 - s * s) * (1 - s * s);
      const float glint = std::exp(-((s + 0.42f) / 0.17f) * ((s + 0.42f) / 0.17f));
      const float m = std::pow(body, 0.7f);
      ImVec4 col{deep.x + (core.x - deep.x) * m, deep.y + (core.y - deep.y) * m, deep.z + (core.z - deep.z) * m, 0};
      col.x += (crest.x - col.x) * glint;
      col.y += (crest.y - col.y) * glint;
      col.z += (crest.z - col.z) * glint;
      col.w = std::clamp(fade * (0.55f * body + 0.75f * glint * body), 0.0f, 1.0f);
      dl->PrimWriteVtx(p + n * (s * half), uv, ImGui::ColorConvertFloat4ToU32(col));
    }
  }
  for (int i = 0; i + 1 < kAlong; ++i) {
    for (int j = 0; j + 1 < kAcross; ++j) {
      const unsigned a = base + i * kAcross + j, b = a + 1, c2 = a + kAcross, d2 = c2 + 1;
      dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)d2);
      dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)d2); dl->PrimWriteIdx((ImDrawIdx)c2);
    }
  }
}

namespace {
// Nudges a control point around a slow loop; each point has its own offset so the shape breathes.
ImVec2 Drift(ImVec2 p, float phase, int k, float amount) {
  const float a = 2 * kPi * (phase + k * 0.137f), b = 2 * kPi * (phase * 2 + k * 0.291f);
  return {p.x + amount * 0.35f * std::sin(a), p.y + amount * std::cos(b)};
}
Ribbon Drifted(Ribbon r, float phase, int seed, float amount) {
  r.p0 = Drift(r.p0, phase, seed, amount);
  r.p1 = Drift(r.p1, phase, seed + 1, amount);
  r.p2 = Drift(r.p2, phase, seed + 2, amount);
  r.p3 = Drift(r.p3, phase, seed + 3, amount);
  return r;
}
} // namespace

void Aurora(ImDrawList* dl, ImVec2 min, ImVec2 max, float phase, float alpha) {
  // As in the reference artwork: a silk fold dropping in from the top centre and lifting away to
  // the right, its bright crest, a second smaller fold at the right edge, and a faint haze. The
  // left of the box (where the search field and the first column sit) stays dark.
  static const Ribbon kRibbons[] = {
    {{0.36f, 0.02f}, {0.56f, 0.62f}, {0.76f, 0.06f}, {1.06f, -0.06f}, 0.42f, 0.13f},
    {{0.40f, -0.18f}, {0.53f, 0.64f}, {0.72f, 0.28f}, {1.06f, -0.12f}, 0.24f, 0.48f},
    {{0.42f, -0.14f}, {0.55f, 0.56f}, {0.74f, 0.20f}, {1.06f, -0.16f}, 0.08f, 0.85f},
    {{0.66f, -0.26f}, {0.77f, 0.30f}, {0.88f, 0.50f}, {1.10f, 0.16f}, 0.18f, 0.40f},
    {{0.68f, -0.26f}, {0.79f, 0.22f}, {0.90f, 0.42f}, {1.10f, 0.08f}, 0.06f, 0.65f},
  };
  dl->PushClipRect(min, max, true);
  int seed = 0;
  for (const Ribbon& r : kRibbons) DrawRibbon(dl, min, max, Drifted(r, phase, seed += 4, 0.06f), alpha);
  dl->PopClipRect();
}

void Wisp(ImDrawList* dl, ImVec2 min, ImVec2 max, float phase, float alpha, bool rising) {
  const Ribbon body = rising ? Ribbon{{-0.15f, 1.05f}, {0.45f, 1.05f}, {0.55f, 0.15f}, {1.15f, -0.05f}, 0.34f, 0.65f}
                             : Ribbon{{-0.20f, 0.55f}, {0.30f, 0.20f}, {0.70f, 0.95f}, {1.20f, 0.60f}, 0.30f, 0.45f};
  Ribbon crest = body;
  crest.width *= 0.35f;
  crest.strength = rising ? 1.0f : 0.8f;
  dl->PushClipRect(min, max, true);
  DrawRibbon(dl, min, max, Drifted(body, phase, 3, 0.05f), alpha);
  DrawRibbon(dl, min, max, Drifted(crest, phase, 3, 0.05f), alpha);
  dl->PopClipRect();
}

} // namespace som::draw
