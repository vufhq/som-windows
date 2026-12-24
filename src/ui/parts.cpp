#define IMGUI_DEFINE_MATH_OPERATORS
#include "parts.h"
#include <algorithm>
#include <cmath>
#include <random>
#include "../artwork.h"
#include "../backdrop.h"
#include "../format.h"
#include "../gpu.h"
#include "../text.h"
#include "imgui_internal.h"

namespace som::ui {

using namespace look;
namespace ly = look::layout;

void Ui::Browse(const std::string& url) const {
  if (url.starts_with("https://") || url.starts_with("http://")) host.open(url);
}

const Ui::Shown& Ui::ShownOf(const Playlist& playlist) {
  if (const Basis basis = BasisOf(app.playlists.Revision()); !(basis == shownFor_)) {
    shown_.clear();
    shownFor_ = basis;
  }
  const auto [at, isNew] = shown_.try_emplace(playlist.id);
  if (isNew) at->second = {app.serverIndex.OnServer(playlist.Songs()), playlist.CoverSongs([&](const Song& s) { return app.player.IsPlayable(s); })};
  return at->second;
}
const Ui::Mine& Ui::MineOnServer() {
  return mine_.Get(BasisOf(app.library.Revision()), [&] {
    return Mine{app.serverIndex.OnServer(app.library.Liked()), app.serverIndex.OnServer(app.library.Recent()), app.serverIndex.OnServer(app.library.RecentAlbums())};
  });
}
Seersucker& Ui::DotsOf(const std::string& genre) {
  return dots_.try_emplace(genre, SeersuckerPalette::ForGenre(genre), SeersuckerPalette::Phase(genre)).first->second;
}

// --- Pictures ---------------------------------------------------------------------------------------

namespace {

struct OrbitPalette { unsigned bg, glow, rings[3]; };
// The website tints covers 2 to 4 with CSS filters (sepia .25, hue-rotate 130deg, sepia .5).
constexpr OrbitPalette kOrbits[4] = {
    {0x111310, 0x262824, {0x777B70, 0xA7A9A0, 0xB9BAB2}},
    {0x14130F, 0x2A2720, {0x817A68, 0xB2AA94, 0xC2BBA7}},
    {0x101015, 0x24222B, {0x747085, 0xA3A0B1, 0xB5B2C1}},
    {0x17140E, 0x2E291F, {0x887B61, 0xB9A989, 0xC8BA9D}},
};
struct Ring { float cx, rx, offset, thickness; };
// The site's .orbit rings, against a cover 260 across.
constexpr Ring kRings[3] = {{0.505f, 0.325f, 23 / 260.0f, 12 / 260.0f}, {0.510f, 0.360f, 0, 16 / 260.0f}, {0.510f, 0.320f, -22 / 260.0f, 11 / 260.0f}};
constexpr float kTilt = -44 * 3.14159265f / 180;
constexpr ImU32 kEdge = Hex(0xFFFFFF, 16 / 255.0f);

// `color` as SwiftUI's .screen blend mode would lay it over something dark.
ImU32 Screened(ImU32 color, float alpha) {
  const int r = color & 0xFF, g = (color >> 8) & 0xFF, b = (color >> 16) & 0xFF, most = std::max({r, g, b, 1});
  return IM_COL32(r * 255 / most, g * 255 / most, b * 255 / most, (int)(alpha * most + 0.5f));
}

std::string FirstLetter(const std::string& name) { return text::Upper(text::Prefix(name, 1)); }
float Middle(const Box& box, float height) { return Snap(box.y + (box.h - height) / 2); }

} // namespace

void Orbital(const Box& box, int index, float rounding, ImDrawFlags corners) {
  ImDrawList* dl = Dl();
  const OrbitPalette& palette = kOrbits[index & 3];
  dl->AddRectFilled(box.Min(), box.Max(), Hex(palette.bg), rounding, corners);
  const Clip clip(box);
  const float s = std::max(box.w, box.h);
  const ImVec2 at = box.Center() - ImVec2(s / 2, s / 2);
  for (int k = 0; k < 5; ++k) dl->AddCircleFilled(at + ImVec2(s * 0.7f, s * 0.7f), s * (0.30f - (float)k * 0.05f), Hex(palette.glow, 0.28f));
  const bool mini = s < S(64);
  const ImVec2 axis(-std::sin(kTilt), std::cos(kTilt));
  for (int i = 0; i < 3; ++i) {
    const Ring& ring = kRings[i];
    const float t = mini ? s * 3 / 39 : s * ring.thickness;
    const float offset = mini ? (ring.offset > 0 ? 3.0f : ring.offset < 0 ? -3.0f : 0.0f) / 39 * s : ring.offset * s;
    const ImVec2 center = at + ImVec2(s * ring.cx, s * 0.515f) + axis * offset, radius(s * ring.rx - t / 2, s * 0.185f - t / 2);
    const auto stroke = [&](ImVec2 by, float grow, ImU32 color, float width) {
      const ImVec2 r = radius + ImVec2(grow, grow);
      if (r.x > 0 && r.y > 0) dl->AddEllipse(center + by, r, color, kTilt, 0, width);
    };
    // Its shadow, the ring itself, then light inside it and shade outside.
    stroke({t * 0.15f, t * 0.35f}, t * 0.2f, Black(120 / 255.0f), t * 0.7f);
    stroke({0, 0}, 0, Hex(palette.rings[i]), t);
    stroke({-t * 0.06f, -t * 0.12f}, -t * 0.3f, Ink(80 / 255.0f), t * 0.26f);
    stroke({t * 0.06f, t * 0.12f}, t * 0.32f, Black(100 / 255.0f), t * 0.22f);
  }
}

std::vector<uint8_t> LittleOrbital(int index) {
  constexpr int kSide = Backdrop::kSide;
  const OrbitPalette& palette = kOrbits[index & 3];
  std::vector<uint8_t> out((size_t)kSide * kSide * 4, 255);
  for (int y = 0; y < kSide; ++y)
    for (int x = 0; x < kSide; ++x) {
      const ImVec2 p((x + 0.5f) / kSide, (y + 0.5f) / kSide);
      ImU32 color = Hex(palette.bg);
      const float lit = std::hypot(p.x - 0.7f, p.y - 0.7f);
      for (int k = 0; k < 5; ++k) if (lit < 0.30f - (float)k * 0.05f) color = Mix(color, Hex(palette.glow), 0.28f);
      for (int i = 0; i < 3; ++i) {
        // How far the point is from the ring, in the ring's own upright frame.
        const Ring& ring = kRings[i];
        const ImVec2 d = p - ImVec2(ring.cx - std::sin(kTilt) * ring.offset, 0.515f + std::cos(kTilt) * ring.offset);
        const ImVec2 at(d.x * std::cos(kTilt) + d.y * std::sin(kTilt), d.y * std::cos(kTilt) - d.x * std::sin(kTilt)), r(ring.rx - ring.thickness / 2, 0.185f - ring.thickness / 2);
        const float reach = std::hypot(at.x / r.x, at.y / r.y), slope = std::hypot(at.x / (r.x * r.x), at.y / (r.y * r.y));
        const float away = slope > 0 ? std::abs(reach - 1) * reach / slope : 1;
        color = Mix(color, Hex(palette.rings[i]), std::clamp((ring.thickness / 2 - away) * kSide + 0.5f, 0.0f, 1.0f));
      }
      for (int c = 0; c < 3; ++c) out[((size_t)y * kSide + x) * 4 + c] = (uint8_t)(color >> (c * 8));
    }
  return out;
}

void Artwork(const std::string& artwork, int64_t seed, const Box& box, float rounding, ImDrawFlags corners) {
  if (!Seen(box)) return;
  const float side = std::max(box.w, box.h);
  const artwork::Cover cover = artwork::Get(artwork, side);
  if (!cover || cover.fade < 1) Orbital(box, (int)((uint64_t)std::abs(seed) % 4), rounding, corners);
  if (cover) {
    // Filling the box, from the middle of the picture.
    const ImVec2 size = cover.uv1 - cover.uv0, in = size * ImVec2(1 - box.w / side, 1 - box.h / side) * 0.5f;
    Dl()->AddImageRounded(cover.texture, box.Min(), box.Max(), cover.uv0 + in, cover.uv1 - in, Ink(cover.fade), rounding, corners);
    if (cover.fade < 1) Animate();
  }
  Dl()->AddRect(box.Min(), box.Max(), kEdge, rounding, 1.0f, corners);
}

void PlaylistArt(Ui& ui, const Playlist& playlist, const Box& box, float rounding) {
  if (!Seen(box)) return;
  const std::vector<Song>& covers = ui.ShownOf(playlist).covers;
  if (covers.size() >= 4) {
    const float half = Snap(box.w / 2);
    const Box tiles[4] = {{box.x, box.y, half, half}, {box.x + half, box.y, box.w - half, half}, {box.x, box.y + half, half, box.h - half}, {box.x + half, box.y + half, box.w - half, box.h - half}};
    constexpr ImDrawFlags kCorner[4] = {ImDrawFlags_RoundTopLeft, ImDrawFlags_RoundTopRight, ImDrawFlags_RoundBottomLeft, ImDrawFlags_RoundBottomRight};
    for (int i = 0; i < 4; ++i) Artwork(covers[(size_t)i].artwork, covers[(size_t)i].albumId, tiles[i], rounding, kCorner[i]);
  } else if (!covers.empty()) Artwork(covers[0].artwork, covers[0].albumId, box, rounding);
  else {
    Fill(box, kBg, rounding);
    Gradient(box, {box.Right(), box.y}, {box.x, box.Bottom()}, Faded(kGlowDeep, 0.55f), kCard, rounding);
    Symbol(Icon::NoteList, box.Center(), box.w / Scale() * 0.32f, Ink(0.7f));
  }
  Border(box, Ink(0.06f), rounding);
}

void Monogram(const Box& box, const std::string& name, const Style& style, float ink) {
  Fill(box, kSurface, box.w / 2);
  TextIn(box, Ink(ink), FirstLetter(name), Aligned(style, Align::Center));
  Border(box, Ink(ink::kBorder), box.w / 2);
}

void Portrait(Ui& ui, const ServerArtist& artist, const Box& box) {
  if (!Seen(box)) return;
  const ServerIndex::ArtistAlbums albums = ui.app.serverIndex.AlbumsOf(artist);
  for (const auto* list : {&albums.own, &albums.appearsOn})
    for (const ServerAlbum* album : *list)
      if (!album->artwork.empty()) return Artwork(album->artwork, album->id, box, box.w / 2);
  Monogram(box, artist.name, Sys(box.w / Scale() * 0.36f, Weight::Semibold), 0.8f);
}

void Avatar(const AuthUser* user, const Box& box) {
  Fill(box, Ink(0.14f), box.w / 2);
  TextIn(box, Ink(0.95f), user ? user->Initial() : "?", Aligned(Sys(box.w / Scale() * 0.42f, Weight::Semibold), Align::Center));
  Border(box, Ink(0.1f), box.w / 2);
}

void Explicit(ImVec2 at, float size) {
  const Box box{at.x, at.y, S(size), S(size)};
  Fill(box, Ink(0.2f), S(size * 0.18f));
  TextIn(box, Ink(0.8f), "E", Aligned(Sys(size * 0.74f, Weight::Medium), Align::Center));
}

float WidthOf(const Bars& bars) { return S((float)bars.count * bars.width + (float)(bars.count - 1) * bars.gap); }
void Waveform(ImVec2 left, const Bars& bars, bool playing, ImU32 color) {
  constexpr double kPhase[] = {0.00, 0.35, 0.70, 0.15, 0.55, 0.90, 0.25, 0.62, 0.05, 0.45, 0.80, 0.30};
  const bool moving = playing && !Still();
  for (int i = 0; i < bars.count; ++i) {
    const double level = moving ? 0.35 + 0.65 * (1 - std::cos((Now() + kPhase[i % 12]) * 2 * 3.14159265)) / 2 : 0.35;
    const float w = S(bars.width), h = std::max(w, S(bars.height) * (float)level);
    Fill({left.x + S((float)i * (bars.width + bars.gap)), left.y - h / 2, w, h}, color, w / 2);
  }
  if (moving) AnimateAt(30);
}

float Logotype(ImVec2 at, float size, float opacity) {
  const float width = type::Logotype(Dl(), at, S(size), Ink(opacity)).x + S(size * 0.04f);
  return width + Text(at + ImVec2(width, S(size * 0.08f)), Ink(opacity), "™", Sys(size * 0.28f, Weight::Semibold)).x;
}

ImVec2 ShadedText(ImVec2 at, ImU32 color, std::string_view text, const Style& style, float width, float radius, float offsetY) {
  type::Draw(Dl(), at + ImVec2(0, S(offsetY)), Black(0.5f), text, style, width, S(radius));
  return Text(at, color, text, style, width);
}

float SymbolWidth(Icon icon, float size) {
  float share = 1.05f;
  switch (icon) {
  case Icon::Play: case Icon::PlayOutline: share = 0.86f; break;
  case Icon::Pause: share = 0.74f; break;
  case Icon::Shuffle: case Icon::Sync: share = 1.24f; break;
  case Icon::CloudSlash: case Icon::CloudWarning: share = 1.3f; break;
  case Icon::Plus: share = 0.9f; break;
  case Icon::Infinity: share = 1.3f; break;
  default: break;
  }
  return S(size * share);
}

Style Shrunk(std::string_view text, Style style, float width, float least) {
  const float size = style.size;
  for (float share = 1; share >= least; share -= 0.05f) {
    style.size = size * share;
    Style whole = style;
    whole.lines = 0;
    if (Measure(text, whole, width).y <= type::LineHeight(style) * (float)style.lines + 1) return style;
  }
  style.size = size * least;
  return style;
}

void SmokeBehind(Ui& ui, const Box& view, float intensity) {
  Fill(view, kBg);
  if (!Smoke::Available()) {
    const ImU32 stops[] = {Accent(0.3f * intensity), Accent(0)};
    return Glow(view, {view.Right(), view.y}, S(420), stops);
  }
  const auto rgb = [](ImU32 c) { return Vec3{(float)(c & 0xFF) / 255, (float)((c >> 8) & 0xFF) / 255, (float)((c >> 16) & 0xFF) / 255}; };
  ui.smoke.palette = Smoke::Palette::Around(rgb(Accent()), rgb(kBg));
  ui.smoke.strength = 0.6f * intensity;
  ui.smoke.Draw(Dl(), view.Min(), view.Max(), Scale(), Now(), Still());
  if (!Still()) AnimateAt(ui.host.saver ? 30 : 60);
}

Missing::Missing(bool missing) : missing_(missing) { if (missing_) gpu::BeginTone(Dl(), 0); }
Missing::~Missing() {
  if (!missing_) return;
  group_.Fade(0.4f);
  gpu::EndTone(Dl());
}

// --- Buttons ----------------------------------------------------------------------------------------

float PillWidth(const char* label, Icon icon) { return Snap(S(40 + 8) + SymbolWidth(icon, 15) + Measure(label, font::Medium()).x); }
bool Pill(const char* name, ImVec2 at, const char* label, Icon icon, bool primary, bool enabled) {
  const Box box{at.x, at.y, PillWidth(label, icon), S(ly::kHit)};
  const ImGuiID id = ImGui::GetID(name);
  const Touch t = Press(id, box, enabled);
  const float pressed = Settling(id + 1, t.held && t.hovered ? 1.0f : 0.0f, 30);
  const Group group;
  Fill(box, primary ? Accent() : Accent(0.14f), box.h / 2);
  const ImU32 color = primary ? OnAccent() : Accent();
  const float symbol = SymbolWidth(icon, 15);
  Symbol(icon, {box.x + S(20) + symbol / 2, box.Center().y}, 15, color, Weight::Semibold);
  const Style style = font::Medium();
  Text({box.x + S(28) + symbol, Middle(box, type::LineHeight(style))}, color, label, style);
  group.Scale(box.Center(), 1 - 0.04f * pressed);
  if (!enabled) group.Fade(0.5f);
  return t.clicked;
}
bool Pills::Add(const char* label, Icon icon, bool primary) {
  const bool pressed = Pill(label, at_, label, icon, primary);
  at_.x += PillWidth(label, icon) + S(10);
  return pressed;
}

float OutlinePillWidth(const char* label) { return Snap(Measure(label, font::Medium()).x + S(32)); }
bool OutlinePill(const char* id, ImVec2 at, const char* label) {
  const Box box{at.x, at.y, OutlinePillWidth(label), S(36)};
  const Touch t = Press(id, box);
  Border(box, Ink(0.35f * Dim(t)), box.h / 2);
  TextIn(box, Ink(0.95f * Dim(t)), label, Aligned(font::Medium(), Align::Center));
  return t.clicked;
}

bool IconButton(const char* id, ImVec2 center, Icon icon, const IconLook& look) {
  const Touch t = Press(id, Box::Around(center, S(ly::kHit), S(ly::kHit)), look.enabled);
  Symbol(icon, center, look.size, Faded(look.on ? Accent() : Ink(look.enabled ? look.opacity : 0.18f), Dim(t)), Weight::Medium);
  if (look.on) Dl()->AddCircleFilled({center.x, center.y + S(ly::kHit / 2 - 6.5f)}, S(1.5f), Accent());
  return t.clicked;
}

namespace {
Box BadgeOf(const Box& cover) { return {cover.Right() - S(9 + ly::kHit), cover.Bottom() - S(9 + ly::kHit), S(ly::kHit), S(ly::kHit)}; }
}
Touch PressBadge(const Box& cover) { return Press("badge", BadgeOf(cover)); }
void DrawBadge(Ui& ui, const Box& cover, const Touch& touch, bool playing, bool glass) {
  const Box box = BadgeOf(cover);
  if (!Seen(box)) return;
  Shadow(box, box.w / 2, S(8), S(2), Black(0.45f));
  if (glass) gpu::Glass(Dl(), 100 + ui.glass++, box.Min(), box.Max(), box.w / 2, S(12), 1.6f, Hex(0x26262B, 0.4f));
  else Fill(box, Hex(0x3A3A40, 0.85f), box.w / 2);
  if (touch.hovered) Fill(box, Ink(0.08f), box.w / 2);
  Symbol(playing ? Icon::Pause : Icon::Play, box.Center(), 15, Ink(Dim(touch)), Weight::Bold);
}

bool TextLink(const char* id, ImVec2 at, std::string_view text, const Style& style, ImU32 color, float width) {
  const ImVec2 size = Measure(text, style, width);
  const Touch t = Press(id, {at.x, at.y, size.x, size.y});
  Text(at, Faded(color, Dim(t)), text, style, width);
  return t.clicked;
}

int ChipBar(const char* name, const Box& view, const std::vector<const char*>& titles, int chosen, Scrolled& scroll, const Chips& look) {
  const Id scope(name);
  const float height = S(look.compact ? ly::kCompactChipHeight : ly::kChipHeight), pad = S(look.compact ? 14.0f : 18.0f), gap = S(look.compact ? 8.0f : 10.0f);
  const Style style = Sys(look.compact ? 14.0f : 15.0f, Weight::Medium);
  std::vector<float> widths;
  float content = S(look.inset) * 2 + gap * (float)(titles.size() - 1), before = S(look.inset);
  for (const char* title : titles) {
    widths.push_back(Snap(Measure(title, style).x + pad * 2));
    if ((int)widths.size() <= chosen) before += widths.back() + gap;
    content += widths.back();
  }
  if (look.show) {
    scroll.limit = std::max(0.0f, content - view.w);
    scroll.Jump(std::clamp(before + widths[(size_t)chosen] / 2 - view.w / 2, 0.0f, scroll.limit));
  }
  const Clip clip(view);
  float x = view.x + S(look.inset) - ScrollAcross(scroll, "chips", view, content);
  for (int i = 0; i < (int)titles.size(); ++i) {
    const Box box{x, Middle(view, height), widths[(size_t)i], height};
    const ImGuiID id = ImGui::GetID(i);
    const Touch t = Press(id, box);
    const float on = Settling(id + 1, i == chosen ? 1.0f : 0.0f, 16), dim = Dim(t);
    Fill(box, Faded(Mix(kChip, kChipSelected, on), dim), height / 2);
    Border(box, Ink((0.06f + 0.06f * on) * dim), height / 2);
    TextIn(box, Ink((0.78f + 0.22f * on) * dim), titles[(size_t)i], Aligned(style, Align::Center));
    if (t.clicked) chosen = i;
    x += box.w + gap;
  }
  return chosen;
}

// --- Headings and notes -----------------------------------------------------------------------------

void PageHeader(Flow& flow, const std::string& title, const std::string& subtitle, bool greeting) {
  if (greeting) {
    const std::string words = format::Greeting();
    const Style style = font::Detail();
    const float line = type::LineHeight(style), star = S(11);
    const Box row = flow.Take(line);
    const float width = Measure(words, style).x;
    Text({row.Right() - star - S(6) - width, row.y}, Ink(0.6f), words, style);
    Symbol(Icon::Asterisk, {row.Right() - star / 2, row.Center().y}, 11, Ink(ink::kMuted), Weight::Medium);
    flow.Gap(10 + 6);
  }
  flow.y += Text({flow.x, flow.y}, Ink(1), title, Sys(ly::kPageTitle, Weight::Bold, 2), flow.w).y;
  if (!subtitle.empty()) {
    flow.Gap(6);
    flow.y += Text({flow.x, flow.y}, Ink(ink::kSecondary), subtitle, font::Body(2), flow.w).y;
  }
  flow.Gap(18);
}

bool SectionHeader(Flow& flow, const Heading& heading) {
  const Id scope(heading.title.c_str());
  bool pressed = false;
  const Style detail = font::Detail();
  const float link = heading.link.empty() ? 0 : Measure(heading.link, detail).x;
  const float arrow = heading.chevron ? S(5 + heading.size * 0.6f) : 0;
  const Style style = Sys(heading.size, Weight::Bold, 0);
  const float room = flow.w - arrow - (link > 0 ? link + S(12) : 0);
  const ImVec2 size = Measure(heading.title, style, room);
  float dim = 1;
  if (heading.chevron) {
    const Touch t = Press("open", {flow.x, flow.y, size.x + arrow, size.y});
    pressed = t.clicked;
    dim = Dim(t);
    Symbol(Icon::ChevronRight, {flow.x + size.x + S(5 + heading.size * 0.22f), flow.y + size.y / 2}, heading.size * 0.6f, Ink(ink::kMuted * dim), Weight::Bold);
  }
  Text({flow.x, flow.y}, Ink(dim), heading.title, style, room);
  if (link > 0) pressed = TextLink("link", {flow.x + flow.w - link, Snap(flow.y + 0.952f * (style.size - detail.size))}, heading.link, detail, Accent());
  flow.y += size.y;
  if (!heading.subtitle.empty()) {
    flow.Gap(4);
    Paragraph(flow, Ink(ink::kSecondary), heading.subtitle, detail);
  }
  flow.Gap(spacing::kHeading);
  return pressed;
}

void TrackedCaption(Flow& flow, std::string_view text, float opacity) {
  Style style = Sys(11, Weight::Medium);
  style.tracking = style.size * 0.11f;
  flow.y += Text({flow.x, flow.y}, Ink(opacity), text::Upper(text), style, flow.w).y;
}

void Skeleton(Flow& flow, int rows) {
  const float pulse = 0.035f + 0.02f * (0.5f + 0.5f * (Still() ? 0.0f : (float)std::sin(Now() * 3)));
  for (int i = 0; i < rows; ++i) {
    if (i > 0) flow.Gap(14);
    const Box row = flow.Take(S(44));
    if (!Seen(row)) continue;
    Fill({row.x, row.y, S(44), S(44)}, Ink(pulse), S(radius::kThumb));
    Fill({row.x + S(58), row.y + S(9), S(140 + (float)(i % 3) * 40), S(10)}, Ink(pulse), S(5));
    Fill({row.x + S(58), row.y + S(27), S(90 + (float)(i % 2) * 30), S(8)}, Ink(pulse * 0.8f), S(4));
  }
  if (!Still()) AnimateAt(20);
}

bool ErrorBlock(Flow& flow, const char* message) {
  const Id scope(message);
  Paragraph(flow, Ink(0.8f), message, font::Body());
  flow.Gap(4);
  Paragraph(flow, Ink(ink::kFaint), "Check your connection, then try again.", font::Detail());
  flow.Gap(14 + 4);
  return Pills(flow).Add("Try again", Icon::ArrowClockwise);
}

void EmptyState(Flow& flow, Icon icon, const std::string& title, const std::string& message) {
  flow.Gap(48);
  const Box picture = flow.Take(S(48));
  Symbol(icon, picture.Center(), 40, Ink(0.22f));
  flow.Gap(16 + 8);
  Paragraph(flow, Ink(0.9f), title, Aligned(font::Heading(), Align::Center));
  flow.Gap(8);
  Paragraph(flow, Ink(ink::kSecondary), message, Aligned(font::Body(), Align::Center));
  flow.Gap(48);
}

void Quiet(Flow& flow, const std::string& text) { Paragraph(flow, Ink(ink::kMuted), text, font::Body()); }

void NothingOnServer(Ui& ui, Flow& flow, const char* message, bool compact) {
  constexpr const char* kNoServer = "Add your music server in Settings to see your music here.";
  const bool hasServer = ui.app.serverIndex.GetState() != ServerIndex::State::NotSetUp;
  if (compact) Quiet(flow, hasServer ? message : kNoServer);
  else EmptyState(flow, hasServer ? Icon::Note : Icon::Server, hasServer ? "Not on your server yet" : "No music server", hasServer ? message : kNoServer);
}

void HiddenSongs(Flow& flow, size_t count) {
  if (count == 0) return;
  flow.Gap(4);
  Paragraph(flow, Ink(ink::kFaint), count == 1 ? "1 more song isn't on your server yet." : Count((long long)count) + " more songs aren't on your server yet.", font::Detail());
}

void ServerListPending(Ui& ui, Flow& flow) {
  switch (ui.app.serverIndex.GetState()) {
  case ServerIndex::State::NotSetUp: return NothingOnServer(ui, flow, "");
  case ServerIndex::State::Idle:
  case ServerIndex::State::Syncing: return Skeleton(flow, 6); // once the list is here, there is always something in it
  case ServerIndex::State::Failed:
    if (ErrorBlock(flow, "som couldn't get the list of songs on your server, or it has none yet.")) ui.app.serverIndex.RefreshList(ServerIndex::Refresh::Full);
  }
}

void SyncStatus(Ui& ui, float right, float middle, float width) {
  const PlaylistStore& playlists = ui.app.playlists;
  std::string words;
  std::optional<Icon> icon;
  switch (playlists.GetSync()) {
  case PlaylistStore::Sync::Syncing: words = "Syncing"; break;
  case PlaylistStore::Sync::Offline: words = "Offline"; icon = Icon::CloudSlash; break;
  case PlaylistStore::Sync::Failed: words = playlists.SyncMessage(); icon = Icon::CloudWarning; break;
  case PlaylistStore::Sync::Idle:
    if (playlists.UnsentCount() == 0) return;
    words = "Waiting to sync";
    icon = Icon::Sync;
  }
  const Style style = font::Detail();
  const float picture = icon ? SymbolWidth(*icon, 13) : S(10), room = std::max(0.0f, width - picture - S(6));
  const ImVec2 size = Measure(words, style, room);
  const float x = right - std::min(size.x, room) - S(6) - picture;
  if (icon) Symbol(*icon, {x + picture / 2, middle}, 13, Ink(ink::kMuted));
  else Spinner({x + picture / 2, middle}, 10);
  Text({x + picture + S(6), Snap(middle - size.y / 2)}, Ink(ink::kMuted), words, style, room);
}

// --- Songs ------------------------------------------------------------------------------------------

std::vector<MenuItem> SongMenu(Ui& ui, const Song& song, const std::optional<EntryRef>& entry) {
  AppModel& app = ui.app;
  std::vector<MenuItem> items;
  const auto add = [&](std::string title, Icon icon, std::function<void()> act, bool enabled = true) -> MenuItem& {
    MenuItem item;
    item.title = std::move(title);
    item.icon = icon;
    item.act = std::move(act);
    item.enabled = enabled;
    return items.emplace_back(std::move(item));
  };
  const auto plain = [](std::string title, std::function<void()> act) {
    MenuItem item;
    item.title = std::move(title);
    item.act = std::move(act);
    return item;
  };
  const bool playable = app.player.IsPlayable(song);
  add("Play next", Icon::PlayNext, [&app, song] { app.player.PlayNext(song); }, playable);
  add("Add to queue", Icon::AddToQueue, [&app, song] { app.player.AddToQueue(song); }, playable);

  // A new playlist first, then the listener's, most recently changed first.
  MenuItem fresh = plain("New Playlist\u2026", [&ui, song] { ui.dialogs.NewPlaylist({song}); });
  fresh.icon = Icon::Plus;
  std::vector<MenuItem> lists{std::move(fresh)};
  if (!app.playlists.Playlists().empty()) lists.push_back(MenuItem::Line());
  for (const Playlist& playlist : app.playlists.Playlists()) lists.push_back(plain(playlist.name, [&app, song, id = playlist.id] { app.AddToPlaylist({song}, id); }));
  add("Add to playlist", Icon::NoteList, {}, app.playlists.IsOpen()).more = std::move(lists);

  const bool hidesSong = app.blocklist.SongIds().contains(song.id), hidesArtist = song.artistId != 0 && app.blocklist.ArtistIds().contains(song.artistId);
  if (!hidesSong || !hidesArtist) {
    std::vector<MenuItem> which;
    if (!hidesSong) which.push_back(plain("This song", [&app, song] { app.NotInterested(song); }));
    if (song.artistId != 0 && !hidesArtist) which.push_back(plain("Songs by " + song.artist, [&app, song] { app.NotInterestedInArtistOf(song); }));
    if (!which.empty()) add("Not interested", Icon::ThumbsDown, {}).more = std::move(which);
  }
  if (entry) add("Remove from this playlist", Icon::MinusCircle, [&app, at = *entry] { app.playlists.Remove({at.entry}, at.playlist); }).destructive = true;
  if (song.albumId != 0) add("Go to album", Icon::Stack, [&ui, id = song.albumId] { ui.Go(Route::Album(id)); });
  if (song.artistId != 0) add("Go to artist", Icon::Person, [&ui, id = song.artistId] { ui.Go(Route::Artist(id)); });
  const bool liked = app.IsLiked(song);
  add(liked ? "Remove from Liked songs" : "Add to Liked songs", liked ? Icon::HeartSlash : Icon::Heart, [&app, song] { app.ToggleLike(song); });
  if (app.library.IsRecent(song.id)) add("Remove from Recently Played", Icon::MinusCircle, [&app, id = song.id] { app.library.RemoveRecent(id); }).destructive = true;
  if (!song.viewUrl.empty()) add("Open in Apple Music", Icon::ArrowUpRight, [&ui, url = song.viewUrl] { ui.Browse(url); });
  return items;
}

void SongOptions(Ui& ui, const Box& box, const Song& song, bool upright, const std::optional<EntryRef>& entry) {
  const Touch t = Press("options", box);
  if (upright) {
    const ImU32 color = Ink(0.95f * Dim(t));
    for (int i = -1; i <= 1; ++i) Dl()->AddCircleFilled(box.Center() + ImVec2(0, S(17 * 0.32f) * (float)i), S(17 * 0.1f), color);
  } else Symbol(Icon::Ellipsis, box.Center(), 14, Ink(ink::kMuted * Dim(t)), Weight::Semibold);
  if (t) ui.menus.Open(SongMenu(ui, song, entry), box);
}

namespace {

struct RowParts { float words, title, height; }; // the width of the words, and of the title's own; and how high they are
RowParts PartsOf(const Song& song, float width, const RowLook& look, bool liked, bool current) {
  const float clock = Measure(format::Clock(song.Duration()), Digits(font::Detail())).x;
  RowParts parts;
  parts.words = std::max(S(40), width - S(16 + ly::kHit) - S(look.artwork ? 52.0f : 26.0f) - S(10) - S(28) - clock - (liked ? S(15 + 10) : 0));
  parts.title = parts.words - (song.explicit_ ? S(19) : 0);
  parts.height = Measure(song.title, current ? font::Medium(2) : font::Body(2), parts.title).y + S(3) + type::LineHeight(font::Detail());
  return parts;
}

} // namespace

float SongRowHeight(const Song& song, float width, const RowLook& look) {
  return Snap(std::max(S(look.artwork ? 52 : ly::kHit), PartsOf(song, width, look, false, false).height) + S(12));
}

Touch SongRow(Ui& ui, const Box& box, const Song& song, size_t index, const RowLook& look) {
  if (!Seen(box)) return {};
  const Id scope((int64_t)index);
  const Player& player = ui.app.player;
  const bool current = player.Current() && player.Current()->id == song.id, over = Over(box), liked = ui.app.IsLiked(song);
  const Box options{box.Right() - S(8 + ly::kHit), Middle(box, S(ly::kHit)), S(ly::kHit), S(ly::kHit)};
  if (current) Fill(box, Accent(0.1f), S(radius::kArt));
  else if (over) Fill(box, Ink(ink::kHover), S(radius::kArt));
  if (RightClicked(box)) ui.menus.Open(SongMenu(ui, song, look.entry));
  if (over) SongOptions(ui, options, song, false, look.entry);

  const Touch touch = Press("play", {box.x, box.y, options.x - box.x, box.h});
  const Missing missing(!player.IsPlayable(song));
  const Group group;
  const RowParts parts = PartsOf(song, box.w, look, liked, current);
  float x = box.x + S(8);
  if (look.artwork) {
    Artwork(song.artwork, song.albumId, {x, Middle(box, S(52)), S(52), S(52)}, S(radius::kThumb));
    x += S(52 + 10);
  } else {
    if (current && player.ShowPlaying()) Waveform({x + (S(26) - WidthOf({})) / 2, box.Center().y}, {}, true, Accent());
    else {
      const int number = look.trackNumbers && song.trackNumber > 0 ? song.trackNumber : (int)index + 1;
      TextIn({x, box.y, S(26), box.h}, current ? Accent() : Ink(ink::kMuted), std::to_string(number), Aligned(Digits(font::Body()), Align::Center));
    }
    x += S(26 + 10);
  }
  float y = Middle(box, parts.height);
  const ImVec2 title = Text({x, y}, current ? Accent() : Ink(0.95f), song.title, current ? font::Medium(2) : font::Body(2), parts.title);
  if (song.explicit_) Explicit({x + title.x + S(6), Snap(y + (title.y - S(13)) / 2)}, 13);
  y += title.y + S(3);
  Text({x, y}, Ink(ink::kSecondary), song.artist, font::Detail(), parts.words);
  const std::string clock = format::Clock(song.Duration());
  const Style digits = Digits(font::Detail());
  const float clockWidth = Measure(clock, digits).x;
  Text({options.x - clockWidth, Middle(box, type::LineHeight(digits))}, Ink(ink::kMuted), clock, digits);
  if (liked) Symbol(Icon::HeartFill, {options.x - clockWidth - S(10 + 7.5f), box.Center().y}, 14, Accent());
  group.Fade(Dim(touch));
  return touch;
}

void SongTable(Ui& ui, Flow& flow, Rows& rows, const std::vector<Song>& songs, const TableLook& look, const std::function<void(int)>& play) {
  const RowLook row{look.artwork, look.trackNumbers, {}};
  const size_t count = std::min(songs.size(), look.limit);
  const float caption = S(14 + 6) + type::LineHeight(Sys(11, Weight::Medium)) + S(2);
  const auto startsDisc = [&](size_t i) { return look.trackNumbers && songs[i].discCount > 1 && (i == 0 || songs[i - 1].discNumber != songs[i].discNumber); };
  int chosen = -1;
  rows.Draw(flow, count, 2, S(look.artwork ? 64.0f : 49.0f), [&](size_t i) { return SongRowHeight(songs[i], flow.w, row) + (startsDisc(i) ? caption : 0); }, [&](size_t i, Box box) {
    if (startsDisc(i)) {
      Flow heading{box.x + S(8), box.y + S(14), box.w};
      TrackedCaption(heading, "Disc " + std::to_string(songs[i].discNumber));
      box.y += caption;
      box.h -= caption;
    }
    if (SongRow(ui, box, songs[i], i, row)) chosen = (int)i;
  });
  if (chosen >= 0) play(chosen);
}

int AnyOf(size_t count) {
  static std::mt19937 random{std::random_device{}()};
  return count == 0 ? 0 : (int)std::uniform_int_distribution<size_t>(0, count - 1)(random);
}

void PlayAndShuffle(Ui& ui, Flow& flow, const std::vector<Song>& songs) {
  Pills pills(flow);
  if (pills.Add("Play", Icon::Play, true)) ui.app.player.Play(songs, 0);
  if (pills.Add("Shuffle", Icon::Shuffle)) ui.app.player.Play(songs, AnyOf(songs.size()), true);
}

bool Reorder::Row(size_t index, const Box& box, const Touch& touch) {
  const ImGuiIO& io = ImGui::GetIO();
  if (from_ < 0 && touch.held && std::abs(io.MousePos.y - io.MouseClickedPos[0].y) > S(6)) {
    from_ = (int)index;
    held_ = io.MouseClickedPos[0].y - box.y;
    ImGui::ClearActiveID(); // so letting go of it doesn't play it
  }
  if (from_ < 0) return false;
  if (index == 0) to_ = -1;
  if (to_ < 0 && io.MousePos.y < box.Center().y) {
    to_ = (int)index;
    above_ = box.y;
  }
  below_ = box.Bottom();
  if ((int)index != from_) return false;
  row_ = box;
  return true;
}

std::optional<Reorder::Move> Reorder::End(const Box& view, Scrolled& scroll, size_t count, const std::vector<Song>& songs) {
  if (from_ < 0) return {};
  const ImGuiIO& io = ImGui::GetIO();
  const int from = from_, to = to_ < 0 ? (int)count : to_;
  if (!io.MouseDown[0] || (size_t)from >= songs.size()) {
    from_ = to_ = -1;
    if ((size_t)from >= songs.size() || to == from || to == from + 1) return {};
    return Move{from, to};
  }
  Animate();
  const float y = Snap(to_ < 0 ? below_ : above_);
  Fill({view.x, y - S(1), view.w, S(2)}, Accent(), S(1));
  const Box box{row_.x, io.MousePos.y - held_, row_.w, row_.h};
  const Group group;
  Shadow(box, S(radius::kArt), S(12), S(4), Black(0.45f));
  Fill(box, kSurface2, S(radius::kArt));
  const Song& song = songs[(size_t)from];
  const float side = box.h - S(12), x = box.x + S(8);
  Artwork(song.artwork, song.albumId, {x, box.y + S(6), side, side}, S(radius::kThumb));
  const float words = type::LineHeight(font::Body()) + S(3) + type::LineHeight(font::Detail()), at = x + side + S(10), room = box.Right() - at - S(8);
  Text({at, Middle(box, words)}, Ink(0.95f), song.title, font::Body(), room);
  Text({at, Middle(box, words) + type::LineHeight(font::Body()) + S(3)}, Ink(ink::kSecondary), song.artist, font::Detail(), room);
  group.Fade(0.92f);
  constexpr float kReach = 48;
  const float over = std::max(0.0f, view.y + S(kReach) - io.MousePos.y), under = std::max(0.0f, io.MousePos.y - (view.Bottom() - S(kReach)));
  if (over > 0 || under > 0) scroll.Jump(std::clamp(scroll.at + (under - over) * 12 * io.DeltaTime, 0.0f, scroll.limit));
  return {};
}

void QuickPicks(Ui& ui, Flow& flow, Scrolled& scroll, const std::vector<Song>& songs, const std::function<void(int)>& play) {
  constexpr int kRows = ly::kQuickPickRows;
  const float height = S(ly::kQuickPickArt), column = Snap(S(ly::QuickPickColumn(flow.w / Scale() + ly::kPagePadding * 2)));
  const Player& player = ui.app.player;
  int chosen = -1;
  Shelf(flow, scroll, "picks", (songs.size() + kRows - 1) / kRows, column, height * kRows + S(10) * (kRows - 1), [&](size_t c, const Box& at) {
    for (size_t i = c * kRows; i < std::min(songs.size(), (c + 1) * kRows); ++i) {
      const Song& song = songs[i];
      const Id scope((int64_t)i);
      const Box row{at.x, at.y + (height + S(10)) * (float)(i % kRows), at.w, height};
      const Box options{row.Right() - S(ly::kHit), Middle(row, S(ly::kHit)), S(ly::kHit), S(ly::kHit)};
      if (RightClicked(row)) ui.menus.Open(SongMenu(ui, song));
      SongOptions(ui, options, song, true);
      const Touch t = Press("play", {row.x, row.y, options.x - S(14) - row.x, row.h});
      if (t) chosen = (int)i;
      const Group group;
      Artwork(song.artwork, song.albumId, {row.x, row.y, height, height}, S(radius::kArt));
      const bool current = player.Current() && player.Current()->id == song.id;
      const float x = row.x + height + S(14), room = options.x - S(14) - x;
      const Style title = Sys(17, Weight::Semibold), under = Sys(15);
      float y = Middle(row, type::LineHeight(title) + S(4) + type::LineHeight(under));
      const float width = Text({x, y}, current ? Accent() : Ink(1), song.title, title, room - (song.explicit_ ? S(19) : 0)).x;
      if (song.explicit_) Explicit({x + width + S(6), Snap(y + (type::LineHeight(title) - S(13)) / 2)}, 13);
      y += type::LineHeight(title) + S(4);
      Text({x, y}, Ink(ink::kSecondary), song.album.empty() ? song.artist : song.artist + "  \u2022  " + format::AlbumTitle(song.album).title, under, room);
      group.Fade(Dim(t));
    }
  }, true);
  if (chosen >= 0) play(chosen);
}

// --- Albums, playlists, artists and genres -----------------------------------------------------------

Columns Columns::Fit(float width, float least, float most, float gap) {
  Columns c;
  c.gap = S(gap);
  c.count = std::max(1, (int)((width + c.gap) / (S(least) + c.gap)));
  c.width = std::floor((width - c.gap * (float)(c.count - 1)) / (float)c.count);
  if (most > 0) c.width = std::min(c.width, S(most));
  return c;
}

void Shelf(Flow& flow, Scrolled& scroll, const char* name, size_t count, float width, float height, const std::function<void(size_t, const Box&)>& draw, bool stops) {
  const Id scope(name);
  const float pad = S(ly::kPagePadding), gap = S(spacing::kShelf);
  const Box view{flow.x - pad, flow.y, flow.w + pad * 2, height};
  flow.y += height;
  if (count == 0 || !Seen(view)) return;
  const float content = pad * 2 + (float)count * width + (float)(count - 1) * gap;
  const Clip clip(view.Inset(0, -S(4)));
  const float x = view.x + pad - ScrollAcross(scroll, "scroll", view, content, stops ? width + gap : 0);
  for (size_t i = 0; i < count; ++i) {
    const Box box{x + (float)i * (width + gap), view.y, width, height};
    if (box.Right() < view.x || box.x > view.Right()) continue;
    const Id item((int64_t)i);
    draw(i, box);
  }
}

float AlbumCardHeight(const Album& album, float width) {
  return width + S(10) + Measure(format::AlbumTitle(album.title).title, font::Medium(2), width).y + S(2) + type::LineHeight(font::Detail());
}

namespace {

// A cover with its play button, a title under it and a line under that.
struct CardLook { std::string title, detail; bool playing = false, badge = true, missing = false; };
struct CardTouch { bool open = false, play = false; };
CardTouch Card(Ui& ui, const Box& box, const CardLook& look, const std::function<void(const Box&)>& picture) {
  CardTouch out;
  const Box cover{box.x, box.y, box.w, box.w};
  Touch badge;
  if (look.badge) badge = PressBadge(cover);
  out.play = badge.clicked;
  const Touch open = Press("cover", cover);
  const float y = cover.Bottom() + S(10);
  const Style style = font::Medium(2);
  const Touch words = Press("title", {box.x, y, box.w, Measure(look.title, style, box.w).y});
  out.open = open.clicked || words.clicked;
  const Missing missing(look.missing);
  {
    const Group group;
    picture(cover);
    group.Fade(Dim(open));
  }
  if (look.badge) DrawBadge(ui, cover, badge, look.playing, !look.missing);
  const float height = Text({box.x, y}, Ink(0.95f * Dim(words)), look.title, style, box.w).y;
  Text({box.x, y + height + S(2)}, Ink(ink::kSecondary), look.detail, font::Detail(), box.w);
  return out;
}

} // namespace

void AlbumCard(Ui& ui, const Box& box, const Album& album, bool dimsMissing) {
  if (!Seen(box)) return;
  const Id scope(album.id);
  AppModel& app = ui.app;
  const auto play = [&app, id = album.id] { app.PlayAlbum(id); };
  CardLook look;
  look.title = format::AlbumTitle(album.title).title;
  look.detail = album.releaseDate.empty() ? album.artist : album.artist + " \u00B7 " + format::Year(album.releaseDate);
  look.playing = app.player.ShowPlaying() && app.player.Current() && app.player.Current()->albumId == album.id;
  look.missing = dimsMissing && !app.serverIndex.HasSongsFrom(album);
  const CardTouch t = Card(ui, box, look, [&](const Box& cover) { Artwork(album.artwork, album.id, cover, S(radius::kArt)); });
  if (RightClicked(box)) {
    MenuItem start;
    start.title = "Play";
    start.icon = Icon::Play;
    start.act = play;
    std::vector<MenuItem> items{std::move(start)};
    if (app.library.IsRecentAlbum(album.id)) {
      MenuItem forget;
      forget.title = "Remove from Recently Played";
      forget.icon = Icon::MinusCircle;
      forget.destructive = true;
      forget.act = [&app, id = album.id] { app.library.RemoveRecentAlbum(id); };
      items.push_back(std::move(forget));
    }
    ui.menus.Open(std::move(items));
  }
  if (t.play) play();
  else if (t.open) ui.Go(Route::Album(album.id));
}

void AlbumGrid(Ui& ui, Flow& flow, Rows& rows, const std::vector<Album>& albums, bool dimsMissing) {
  const Columns columns = Columns::Fit(flow.w, 140, 240, spacing::kShelf);
  const auto each = [&](size_t row, auto&& f) {
    for (size_t i = row * (size_t)columns.count; i < std::min(albums.size(), (row + 1) * (size_t)columns.count); ++i) f(i, (int)(i % (size_t)columns.count));
  };
  rows.Draw(flow, columns.RowsOf(albums.size()), spacing::kShelf + 8, columns.width + S(48), [&](size_t row) {
    float height = 0;
    each(row, [&](size_t i, int) { height = std::max(height, AlbumCardHeight(albums[i], columns.width)); });
    return Snap(height);
  }, [&](size_t row, const Box& box) {
    // SwiftUI centres what is shorter than its row.
    each(row, [&](size_t i, int column) {
      const float height = AlbumCardHeight(albums[i], columns.width);
      AlbumCard(ui, {box.x + columns.At(column), Middle(box, height), columns.width, height}, albums[i], dimsMissing);
    });
  });
}

void AlbumShelf(Ui& ui, Flow& flow, Scrolled& scroll, const std::vector<Album>& albums) {
  const float width = S(ly::kShelfCard);
  float height = 0;
  for (const Album& album : albums) height = std::max(height, AlbumCardHeight(album, width));
  Shelf(flow, scroll, "albums", albums.size(), width, Snap(height), [&](size_t i, const Box& box) { AlbumCard(ui, box, albums[i], false); });
}

void PlaylistShelf(Ui& ui, Flow& flow, Scrolled& scroll) {
  const float width = S(ly::kShelfCard);
  const std::vector<Playlist>& playlists = ui.app.playlists.Playlists();
  float height = 0;
  for (const Playlist& p : playlists) height = std::max(height, width + S(10) + Measure(p.name, font::Medium(2), width).y + S(2) + type::LineHeight(font::Detail()));
  Shelf(flow, scroll, "playlists", playlists.size(), width, Snap(height), [&](size_t i, const Box& box) {
    const Playlist& playlist = playlists[i];
    const std::vector<Song>& songs = ui.ShownOf(playlist).songs;
    CardLook look;
    look.title = playlist.name;
    look.detail = Count((long long)songs.size(), "song");
    look.badge = !songs.empty();
    const CardTouch t = Card(ui, box, look, [&](const Box& cover) { PlaylistArt(ui, playlist, cover, S(radius::kArt)); });
    if (t.play) ui.app.player.Play(songs, 0);
    else if (t.open) ui.Go(Route::Of(playlist.id));
  });
}

void PlaylistRow(Ui& ui, Flow& flow, const Playlist& playlist, bool menu) {
  const Box box = flow.Take(S(68));
  if (!Seen(box)) return;
  const Id scope(playlist.id.Str().c_str());
  const Touch t = Press("open", box);
  const Group group;
  PlaylistArt(ui, playlist, {box.x, box.y + S(6), S(56), S(56)}, S(radius::kArt));
  const Style title = Sys(17, Weight::Semibold), under = Sys(14);
  const float x = box.x + S(70), y = Middle(box, type::LineHeight(title) + S(3) + type::LineHeight(under));
  Text({x, y}, Ink(1), playlist.name, title, box.Right() - x);
  const size_t count = ui.ShownOf(playlist).songs.size();
  Text({x, y + type::LineHeight(title) + S(3)}, Ink(ink::kSecondary), std::to_string(count) + (count == 1 ? " song" : " songs"), under);
  group.Fade(Dim(t));
  if (menu && RightClicked(box)) {
    AppModel& app = ui.app;
    MenuItem play, rename, remove;
    play.title = "Play";
    play.icon = Icon::PlayOutline;
    play.enabled = !playlist.entries.empty();
    play.act = [&app, songs = playlist.Songs()] { app.player.Play(songs, 0); };
    rename.title = "Rename";
    rename.icon = Icon::Pencil;
    rename.act = [&ui, id = playlist.id] { ui.dialogs.RenamePlaylist(ui.app, id); };
    remove.title = "Delete";
    remove.icon = Icon::Trash;
    remove.destructive = true;
    remove.act = [&ui, id = playlist.id] { ui.dialogs.DeletePlaylist(ui.app, id); };
    ui.menus.Open({play, rename, remove});
  }
  if (t) ui.Go(Route::Of(playlist.id));
}

void LibraryCards(Ui& ui, Flow& flow) {
  const Ui::Mine& mine = ui.MineOnServer();
  const std::vector<Playlist>& playlists = ui.app.playlists.Playlists();
  const std::vector<Song>* lists = playlists.empty() ? nullptr : &ui.ShownOf(playlists[0]).covers;
  const struct { Route route; const char* title; std::string count; Icon icon; const Song* cover; bool glow; } cards[] = {
      {{Route::Kind::Liked}, "Liked Songs", Count((long long)mine.liked.size(), "song"), Icon::Heart, mine.liked.empty() ? nullptr : &mine.liked[0], false},
      {{Route::Kind::Playlists}, "Playlists", Count((long long)playlists.size(), "playlist"), Icon::NoteList, lists && !lists->empty() ? &(*lists)[0] : nullptr, false},
      {{Route::Kind::Recent}, "Recently Played", Count((long long)mine.recent.size(), "song"), Icon::History, mine.recent.empty() ? nullptr : &mine.recent[0], true},
  };
  const Box row = flow.Take(S(ly::kLibraryCardHeight));
  if (!Seen(row)) return;
  const float gap = S(spacing::kTile), width = Snap((std::min(row.w, S(ly::kLibraryCardsMaxWidth)) - gap * 2) / 3), round = S(radius::kCard), inset = S(spacing::kInset);
  for (int i = 0; i < 3; ++i) {
    const auto& card = cards[i];
    const Box box{row.x + (width + gap) * (float)i, row.y, width, row.h};
    const Touch t = Press(card.title, box);
    const Group group;
    if (card.cover) {
      gpu::BeginTone(Dl(), 0.6f);
      Artwork(card.cover->artwork, card.cover->albumId, box, round);
      gpu::EndTone(Dl());
    } else {
      Fill(box, kBg, round);
      GradientDown(box, Ink(0.1f), kCard, round);
    }
    // Dark only where the words are, so the cover shows.
    GradientDown({box.x, box.y + box.h * 0.25f, box.w, box.h * 0.75f}, Black(0), Black(0.8f), round, ImDrawFlags_RoundBottom);
    if (card.glow) {
      const ImU32 stops[] = {Screened(kGlowSoft, 0.75f), Screened(kGlowDeep, 0.35f), Screened(kGlowDeep, 0)};
      Glow(box, {box.Right(), box.y}, S(160), stops, round);
    }
    const Style under = Sys(13), title = Shrunk(card.title, Sys(ly::kCardTitle, Weight::Semibold, 2), box.w - inset * 2, 0.85f);
    float y = box.Bottom() - inset - type::LineHeight(under);
    Text({box.x + inset, y}, Ink(0.7f), card.count, under, box.w - inset * 2);
    y -= S(3) + Measure(card.title, title, box.w - inset * 2).y;
    Text({box.x + inset, y}, Ink(1), card.title, title, box.w - inset * 2);
    const ImVec2 corner(box.Right() - inset - S(9.5f), box.y + inset + S(10));
    Glow(Box::Around(corner, S(40), S(40)), corner, S(16), std::vector<ImU32>{Black(0.3f), Black(0.12f), Black(0)});
    Symbol(card.icon, corner, 17, Ink(0.95f), Weight::Medium);
    Border(box, Ink(0.08f), round);
    group.Fade(Dim(t));
    if (t) ui.Go(card.route);
  }
}

float ArtistChipWidth(const ArtistRef& artist) { return Snap(S(6 + 30 + 10 + 16) + Measure(artist.name, font::Medium()).x); }
void ArtistChip(Ui& ui, const Box& box, const ArtistRef& artist) {
  if (!Seen(box)) return;
  const Id scope(artist.id);
  const Touch t = Press("open", box);
  const Group group;
  Fill(box, Ink(0.05f), box.h / 2);
  Monogram({box.x + S(6), Middle(box, S(30)), S(30), S(30)}, artist.name, font::Caption(), 0.75f);
  TextIn({box.x + S(46), box.y, box.w - S(62), box.h}, Ink(0.92f), artist.name, font::Medium());
  group.Fade(Dim(t));
  if (t) ui.Go(Route::Artist(artist.id));
}

void GenreGrid(Ui& ui, Flow& flow, size_t limit) {
  const ServerIndex& server = ui.app.serverIndex;
  if (server.Albums().empty()) return ServerListPending(ui, flow);
  const std::vector<ServerGenre>& genres = server.Genres();
  if (genres.empty()) return Quiet(flow, "None of the songs on your server have a genre tag yet.");
  const Columns columns = Columns::Fit(flow.w, ly::kGenreCard, 0, spacing::kTile);
  const size_t count = std::min(limit, genres.size());
  const float height = S(96), round = S(radius::kCard);
  for (size_t i = 0; i < count; ++i) {
    const Box box{flow.x + columns.At((int)(i % (size_t)columns.count)), flow.y + (float)(i / (size_t)columns.count) * (height + columns.gap), columns.width, height};
    if (!Seen(box)) continue;
    const ServerGenre& genre = genres[i];
    const Touch t = Press(genre.id.c_str(), box);
    const Group group;
    ui.DotsOf(genre.name).Draw(Dl(), box.Min(), box.Max(), round, Scale(), Now(), Still());
    if (!Still()) AnimateAt(Seersucker::kFramesPerSecond);
    // Keeps the name readable over the brightest dots.
    GradientDown({box.x, box.y + box.h / 2, box.w, box.h / 2}, Black(0), Black(0.55f), round, ImDrawFlags_RoundBottom);
    const float room = box.w - S(28);
    const std::string albums = Count((long long)genre.albums.size(), "album");
    const Style title = Shrunk(genre.name, Sys(17, Weight::Bold, 2), room, 0.8f), under = font::Detail();
    float y = box.Bottom() - S(14) - type::LineHeight(under);
    ShadedText({box.x + S(14), y}, Ink(0.75f), albums, under, room);
    y -= S(2) + Measure(genre.name, title, room).y;
    ShadedText({box.x + S(14), y}, Ink(1), genre.name, title, room);
    Border(box, Ink(0.08f), round);
    group.Fade(Dim(t));
    if (t) ui.Go(Route::Genre(genre.id));
  }
  const float rows = (float)columns.RowsOf(count);
  flow.y += rows * height + (rows - 1) * columns.gap;
}

std::vector<Album> AsAlbums(const ServerIndex::AlbumList& list) {
  std::vector<Album> out;
  out.reserve(list.size());
  for (const ServerAlbum* album : list) out.push_back(album->AsAlbum());
  return out;
}

} // namespace som::ui
