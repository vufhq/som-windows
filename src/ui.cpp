// The som interface: title bar, sidebar, content views, Now Playing pane and transport bar.
// Immediate mode throughout; every surface is drawn with ImDrawList over invisible hit areas.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "app.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

#include "imgui.h"

#include "bridge.h"
#include "draw.h"
#include "settings.h"
#include "theme.h"
#include "tracks.h"
#include "webview.h"

namespace som {
namespace {

using draw::Icon;
using theme::Ink;
namespace ink = theme::ink;

enum class Tab { Home, Discover, Library, Liked, Search };

struct State {
  HWND hwnd = nullptr;
  Bridge bridge;
  Settings settings;
  Chrome chrome;
  RECT playerRect{};
  Tab tab = Tab::Home;
  char query[96] = "";
  int selected = -1;
  float dpi = 1.0f;
  bool animating = false;
  bool seeking = false;
  float seekFraction = 0;
  bool volumeDragging = false;
  bool searchActive = false;
  bool focusSearch = false;
  int errorSeen = 0;
  double errorShownAt = -100;
  std::unordered_map<ImGuiID, float> anims;
};
State g;

inline float S(float v) { return v * g.dpi; }
inline float Fs(ImFont* f) { return f->FontSize; }

// Eases toward `target`, frame-rate independent. Keeps the loop drawing until it settles.
float Anim(ImGuiID id, float target, float speed = 18.0f) {
  auto [it, fresh] = g.anims.try_emplace(id, target);
  float& v = it->second;
  if (!fresh) {
    v += (target - v) * (1.0f - std::exp(-speed * ImGui::GetIO().DeltaTime));
    if (std::fabs(target - v) < 0.004f) v = target;
    else g.animating = true;
  }
  return v;
}

struct Hit {
  bool pressed = false, hovered = false, held = false, doubleClicked = false;
  float hover = 0;
};

Hit HitArea(const char* id, ImVec2 pos, ImVec2 size, bool allowOverlap = false) {
  ImGui::SetCursorScreenPos(pos);
  if (allowOverlap) ImGui::SetNextItemAllowOverlap();
  Hit h;
  h.pressed = ImGui::InvisibleButton(id, ImVec2(std::max(size.x, 1.0f), std::max(size.y, 1.0f)));
  h.hovered = ImGui::IsItemHovered();
  h.held = ImGui::IsItemActive();
  h.doubleClicked = h.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  h.hover = Anim(ImGui::GetItemID(), h.hovered ? 1.0f : 0.0f);
  return h;
}

std::string Clock(double seconds) {
  const int s = std::max(0, (int)seconds);
  char buf[16];
  snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
  return buf;
}

const char* Greeting() {
  const time_t now = time(nullptr);
  tm local{};
  localtime_s(&local, &now);
  const int h = local.tm_hour;
  if (h < 5) return "Good night";
  if (h < 12) return "Good morning";
  if (h < 17) return "Good afternoon";
  if (h < 22) return "Good evening";
  return "Good night";
}

bool IsLiked(int i) { return std::find(g.settings.liked.begin(), g.settings.liked.end(), i) != g.settings.liked.end(); }

void ToggleLike(int i) {
  auto& liked = g.settings.liked;
  if (auto it = std::find(liked.begin(), liked.end(), i); it != liked.end()) liked.erase(it);
  else liked.push_back(i);
  SaveSettings(g.settings);
}

bool IsCurrent(int i) { return g.bridge.State().index == i; }
bool Playing() { return g.bridge.ShowPlaying(); }
float Time() { return (float)ImGui::GetTime(); }

// Play a track, or pause/resume it if it is already the current one.
void Activate(int i) {
  if (IsCurrent(i) && g.bridge.State().ready && g.bridge.State().state != "loading") g.bridge.Toggle();
  else g.bridge.Play(i);
}

bool Matches(const Track& t, const char* q) {
  auto has = [q](const char* s) {
    const size_t n = strlen(q);
    for (const char* p = s; *p; ++p)
      if (_strnicmp(p, q, n) == 0) return true;
    return false;
  };
  return has(t.title) || has(t.artist) || has(t.collection);
}

draw::CoverText CoverDetails(const Fonts& f, int i) {
  return {f.caption, f.title, kTracks[i].artist, kTracks[i].title, i + 1};
}

float CoverTime(int i) { return IsCurrent(i) && Playing() ? Time() : -1.0f; }

// --- Controls -------------------------------------------------------------------------------

bool IconButton(ImDrawList* dl, const char* id, Icon icon, ImVec2 center, float box, float iconSize, float alpha, bool on = false) {
  const Hit h = HitArea(id, center - ImVec2(box, box) * 0.5f, ImVec2(box, box));
  const float a = on ? 1.0f : alpha + (1.0f - alpha) * h.hover;
  const float scale = h.held ? 0.92f : 1.0f + 0.07f * h.hover; // the site's hover: scale(1.07)
  draw::DrawIcon(dl, icon, center, iconSize * scale, Ink(a));
  if (on) dl->AddCircleFilled(center + ImVec2(0, iconSize * 0.78f), S(1.6f), Ink(0.9f));
  return h.pressed;
}

float PillWidth(ImFont* font, const char* label) { return S(46) + draw::TextWidth(font, Fs(font), label) + S(20); }

// .cta / .cta-primary from the website: a round pill that inverts on hover.
bool Pill(ImDrawList* dl, const char* id, ImFont* font, ImVec2 pos, const char* label, Icon icon, bool primary) {
  const ImVec2 size{PillWidth(font, label), S(40)};
  const Hit h = HitArea(id, pos, size);
  const float fill = primary ? 1.0f - h.hover : h.hover;
  const ImVec2 max = pos + size;
  const float r = size.y / 2;
  if (fill > 0.001f) dl->AddRectFilled(pos, max, Ink(fill), r);
  dl->AddRect(pos, max, Ink(primary ? 1.0f : 0.4f + 0.6f * h.hover), r, 0, S(1));
  const ImU32 fg = draw::Mix(Ink(1), theme::kOnInk, fill);
  const float press = h.held ? 0.96f : 1.0f;
  draw::DrawIcon(dl, icon, pos + ImVec2(S(26), size.y / 2), S(15) * press, fg);
  dl->AddText(font, Fs(font), {pos.x + S(42), pos.y + (size.y - Fs(font)) / 2}, fg, label);
  return h.pressed;
}

// A hairline slider (the website's progress bar). Returns true while dragging; `value` is 0..1.
bool Slider(ImDrawList* dl, const char* id, ImVec2 a, float width, float& value, bool& released) {
  const Hit h = HitArea(id, a - ImVec2(0, S(9)), ImVec2(width, S(18)));
  released = ImGui::IsItemDeactivated();
  if (h.held) value = std::clamp((ImGui::GetMousePos().x - a.x) / width, 0.0f, 1.0f);
  const float grow = Anim(ImGui::GetID((std::string(id) + "#grow").c_str()), (h.hovered || h.held) ? 1.0f : 0.0f);
  const float t = S(2) + S(2) * grow;
  dl->AddRectFilled({a.x, a.y - t / 2}, {a.x + width, a.y + t / 2}, Ink(ink::kTrack), t);
  dl->AddRectFilled({a.x, a.y - t / 2}, {a.x + width * value, a.y + t / 2}, Ink(ink::kStrong), t);
  if (grow > 0.01f) dl->AddCircleFilled({a.x + width * value, a.y}, S(5.5f) * grow, Ink(1), 24);
  return h.held;
}

// --- Title bar ------------------------------------------------------------------------------

void TitleBar(ImDrawList* dl, const Fonts& f, float W, float h) {
  dl->AddLine({0, h - 0.5f}, {W, h - 0.5f}, Ink(ink::kHairline));
  draw::Logo(dl, {S(26), h / 2}, S(18), Ink(0.92f));

  // .window-wordmark: centred, quiet.
  const float ww = draw::TextWidth(f.wordmark, Fs(f.wordmark), "som");
  dl->AddText(f.wordmark, Fs(f.wordmark), {(W - ww) / 2, (h - Fs(f.wordmark)) / 2 - S(1)}, Ink(ink::kMuted), "som");

  const float bw = S(46);
  const float cx = W - 3 * bw;
  const float cap = Fs(f.caption) * 0.9f;
  const char* label = "PREVIEW";
  const float lw = draw::TrackedWidth(f.caption, cap, label, cap * 0.11f);
  draw::TextTracked(dl, f.caption, cap, {cx - S(16) - lw, (h - cap) / 2}, Ink(ink::kFaint), label, cap * 0.11f);

  const bool maximized = IsZoomed(g.hwnd);
  struct Button { const char* id; Icon icon; };
  const Button buttons[] = {{"##min", Icon::WinMinimize}, {"##max", maximized ? Icon::WinRestore : Icon::WinMaximize}, {"##close", Icon::WinClose}};
  for (int i = 0; i < 3; ++i) {
    const ImVec2 p{cx + i * bw, 0};
    const Hit hit = HitArea(buttons[i].id, p, {bw, h});
    const bool close = i == 2;
    if (hit.hover > 0.001f) dl->AddRectFilled(p, p + ImVec2(bw, h), close ? draw::WithAlpha(theme::Rgb(196, 43, 28), hit.hover) : Ink(0.06f * hit.hover));
    draw::DrawIcon(dl, buttons[i].icon, p + ImVec2(bw / 2, h / 2), std::round(S(10)), Ink(0.62f + 0.38f * hit.hover));
    if (hit.pressed) {
      if (i == 0) ShowWindow(g.hwnd, SW_MINIMIZE);
      else if (i == 1) ShowWindow(g.hwnd, maximized ? SW_RESTORE : SW_MAXIMIZE);
      else PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
    }
  }
  g.chrome.caption = {0, 0, (LONG)W, (LONG)h};
  g.chrome.controls = {(LONG)cx, 0, (LONG)W, (LONG)h};
}

// --- Sidebar --------------------------------------------------------------------------------

void Sidebar(ImDrawList* dl, const Fonts& f, ImVec2 min, ImVec2 max) {
  dl->AddLine({max.x - 0.5f, min.y}, {max.x - 0.5f, max.y}, Ink(0.045f));
  const float x = min.x + S(14), w = max.x - min.x - S(28);
  float y = min.y + S(18);

  // Search
  const ImVec2 sMin{x, y}, sMax{x + w, y + S(34)};
  const float focus = Anim(ImGui::GetID("##searchfocus"), g.searchActive ? 1.0f : 0.0f);
  dl->AddRectFilled(sMin, sMax, Ink(0.045f + 0.025f * focus), S(9));
  if (focus > 0.01f) dl->AddRect(sMin, sMax, Ink(0.16f * focus), S(9), 0, S(1));
  draw::DrawIcon(dl, Icon::Search, {x + S(18), y + S(17)}, S(15), Ink(ink::kMuted + 0.3f * focus));
  ImGui::SetCursorScreenPos({x + S(32), y + (S(34) - (Fs(f.body) + S(12))) / 2});
  ImGui::SetNextItemWidth(w - S(40));
  if (g.focusSearch) { ImGui::SetKeyboardFocusHere(); g.focusSearch = false; }
  if (ImGui::InputTextWithHint("##search", "Search", g.query, sizeof g.query)) {
    if (g.query[0]) g.tab = Tab::Search;
    else if (g.tab == Tab::Search) g.tab = Tab::Home;
  }
  g.searchActive = ImGui::IsItemActive();
  if (g.searchActive && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    g.query[0] = 0;
    if (g.tab == Tab::Search) g.tab = Tab::Home;
    ImGui::SetWindowFocus(nullptr);
  }
  y += S(34 + 20);

  struct Nav { const char* label; Icon icon; Tab tab; };
  const Nav nav[] = {{"Home", Icon::Home, Tab::Home}, {"Discover", Icon::Discover, Tab::Discover},
                     {"Library", Icon::Library, Tab::Library}, {"Liked", Icon::Heart, Tab::Liked}};
  for (const Nav& n : nav) {
    ImGui::PushID(n.label);
    const ImVec2 a{x, y}, b{x + w, y + S(36)};
    const Hit hit = HitArea("##nav", a, b - a);
    const bool on = g.tab == n.tab;
    const float bg = on ? ink::kActive : ink::kHover * hit.hover;
    if (bg > 0.001f) dl->AddRectFilled(a, b, Ink(bg), S(8));
    const float alpha = on ? 1.0f : ink::kSecondary + (1 - ink::kSecondary) * hit.hover;
    draw::DrawIcon(dl, n.icon, {x + S(20), y + S(18)}, S(17), Ink(alpha));
    dl->AddText(f.body, Fs(f.body), {x + S(40), y + (S(36) - Fs(f.body)) / 2}, Ink(alpha), n.label);
    if (hit.pressed) { g.tab = n.tab; g.query[0] = 0; }
    ImGui::PopID();
    y += S(38);
  }

  y += S(26);
  const float cap = Fs(f.caption);
  draw::TextTracked(dl, f.caption, cap, {x + S(10), y}, Ink(ink::kGhost), "YOUR COLLECTION", cap * 0.11f);
  y += S(24);
  dl->AddText(f.detail, Fs(f.detail), {x + S(10), y}, Ink(0.5f), "Recently played");
  y += S(24);

  // Same order as the website's sidebar.
  for (int i : {0, 2, 1, 3}) {
    ImGui::PushID(i);
    const ImVec2 a{x, y}, b{x + w, y + S(40)};
    const Hit hit = HitArea("##collection", a, b - a);
    if (hit.hover > 0.001f) dl->AddRectFilled(a, b, Ink(ink::kHover * hit.hover), S(8));
    draw::Cover(dl, {x + S(8), y + S(8)}, S(24), i, S(4), CoverTime(i));
    const float alpha = IsCurrent(i) ? 1.0f : ink::kSecondary + (1 - ink::kSecondary) * hit.hover;
    draw::TextEllipsis(dl, f.body, Fs(f.detail) + S(1), {x + S(42), y + (S(40) - Fs(f.detail) - S(1)) / 2}, Ink(alpha), kTracks[i].collection, w - S(72));
    if (IsCurrent(i) && Playing()) draw::Waveform(dl, {b.x - S(22), y + S(20)}, S(12), S(1.5f), S(1.5f), 4, Time(), true, Ink(0.8f));
    if (hit.pressed) Activate(i);
    ImGui::PopID();
    y += S(42);
  }

  const float by = max.y - S(46);
  dl->AddText(f.detail, Fs(f.detail), {x + S(10), by}, Ink(ink::kFaint), "Played via YouTube");
  dl->AddText(f.detail, Fs(f.detail), {x + S(10), by + S(18)}, Ink(0.2f), "som preview " SOM_VERSION);
}

// --- Content views --------------------------------------------------------------------------

struct Layout { float x, y, w; };

float Header(ImDrawList* dl, const Fonts& f, Layout& l, const char* title, const char* subtitle) {
  dl->AddText(f.detail, Fs(f.detail), {l.x, l.y}, Ink(0.6f), Greeting());
  draw::DrawIcon(dl, Icon::Asterisk, {l.x + l.w - S(8), l.y + Fs(f.detail) / 2}, S(13), Ink(ink::kMuted));
  l.y += S(24);
  dl->AddText(f.title, Fs(f.title), {l.x, l.y}, Ink(1), title);
  l.y += Fs(f.title) + S(6);
  if (subtitle) {
    dl->AddText(f.body, Fs(f.body), {l.x, l.y}, Ink(ink::kSecondary), subtitle);
    l.y += Fs(f.body) + S(4);
  }
  l.y += S(24);
  return l.y;
}

void SectionTitle(ImDrawList* dl, const Fonts& f, Layout& l, const char* title, const char* aside) {
  dl->AddText(f.heading, Fs(f.heading), {l.x, l.y}, Ink(1), title);
  if (aside) {
    const float aw = draw::TextWidth(f.detail, Fs(f.detail), aside);
    dl->AddText(f.detail, Fs(f.detail), {l.x + l.w - aw, l.y + Fs(f.heading) - Fs(f.detail) - S(2)}, Ink(ink::kFaint), aside);
  }
  l.y += Fs(f.heading) + S(16);
}

void HeroCard(ImDrawList* dl, const Fonts& f, Layout& l) {
  const PlaybackState& st = g.bridge.State();
  const int i = st.index;
  const float h = S(244), pad = S(24), cover = h - 2 * pad;
  const ImVec2 a{l.x, l.y}, b{l.x + l.w, l.y + h};
  // .player-window: surface, a quiet border, generous rounding.
  dl->AddRectFilled(a, b, theme::kSurface, S(14));
  dl->AddRect(a, b, Ink(ink::kBorder), S(14), 0, S(1));
  const draw::CoverText details = CoverDetails(f, i);
  draw::Cover(dl, a + ImVec2(pad, pad), cover, i, S(6), CoverTime(i), &details);

  const float tx = a.x + pad + cover + S(28), tw = b.x - tx - pad;
  float y = a.y + pad + S(6);
  const float cap = Fs(f.caption);
  const char* label = Playing() ? "PLAYING NOW" : "READY TO PLAY";
  draw::TextTracked(dl, f.caption, cap, {tx, y}, Ink(ink::kFaint), label, cap * 0.11f);
  char num[8];
  snprintf(num, sizeof num, "/ 0%d", i + 1);
  dl->AddText(f.caption, cap, {tx + draw::TrackedWidth(f.caption, cap, label, cap * 0.11f) + S(8), y}, Ink(ink::kGhost), num);
  y += S(24);
  draw::TextEllipsis(dl, f.title, Fs(f.title), {tx, y}, Ink(1), kTracks[i].title, tw);
  y += Fs(f.title) + S(6);
  dl->AddText(f.body, Fs(f.body), {tx, y}, Ink(0.66f), kTracks[i].artist);
  y += Fs(f.body) + S(4);
  char from[96];
  snprintf(from, sizeof from, "from %s", kTracks[i].collection);
  dl->AddText(f.detail, Fs(f.detail), {tx, y}, Ink(ink::kFaint), from);

  const float by = b.y - pad - S(40);
  const bool playing = Playing();
  if (Pill(dl, "##heroplay", f.medium, {tx, by}, playing ? "Pause" : "Play", playing ? Icon::Pause : Icon::Play, true)) g.bridge.Toggle();
  const float px = tx + PillWidth(f.medium, playing ? "Pause" : "Play") + S(10);
  if (Pill(dl, "##heroshuffle", f.medium, {px, by}, st.shuffle ? "Shuffle on" : "Shuffle", Icon::Shuffle, false)) g.bridge.ToggleShuffle();
  if (tw > S(300)) draw::Waveform(dl, {b.x - pad - S(62), by + S(20)}, S(26), S(2), S(3), 12, Time(), playing, Ink(0.75f));
  l.y += h + S(40);
}

void CoverGrid(ImDrawList* dl, const Fonts& f, Layout& l) {
  const int cols = l.w >= S(640) ? 4 : 2;
  const float gap = S(22);
  const float tile = std::min((l.w - gap * (cols - 1)) / cols, S(240));
  const float rowH = tile + S(56);
  for (int i = 0; i < (int)kTracks.size(); ++i) {
    ImGui::PushID(i);
    const ImVec2 p{l.x + (i % cols) * (tile + gap), l.y + (i / cols) * (rowH + gap)};
    const Hit hit = HitArea("##tile", p, {tile, rowH});
    const float lift = S(5) * hit.hover;
    const ImVec2 cp = p - ImVec2(0, lift);
    if (hit.hover > 0.01f) dl->AddRectFilled(cp + ImVec2(S(6), S(14)), cp + ImVec2(tile - S(6), tile + S(10)), IM_COL32(0, 0, 0, (int)(150 * hit.hover)), S(12));
    const draw::CoverText details = CoverDetails(f, i);
    draw::Cover(dl, cp, tile, i, S(8), CoverTime(i), &details);

    const bool current = IsCurrent(i) && Playing();
    const float badge = current ? 1.0f : hit.hover;
    if (badge > 0.01f) {
      const ImVec2 c = cp + ImVec2(tile - S(28), tile - S(28));
      dl->AddCircleFilled(c + ImVec2(0, S(2)), S(20), IM_COL32(0, 0, 0, (int)(110 * badge)), 32);
      dl->AddCircleFilled(c, S(19) * (0.85f + 0.15f * badge), Ink(badge), 32);
      draw::DrawIcon(dl, current ? Icon::Pause : Icon::Play, c + ImVec2(current ? 0 : S(1), 0), S(15), draw::WithAlpha(theme::kOnInk, badge));
    }
    draw::TextEllipsis(dl, f.medium, Fs(f.medium), {p.x, p.y + tile + S(12)}, Ink(0.95f), kTracks[i].collection, tile);
    draw::TextEllipsis(dl, f.detail, Fs(f.detail), {p.x, p.y + tile + S(32)}, Ink(ink::kSecondary), kTracks[i].artist, tile);
    if (hit.pressed) Activate(i);
    ImGui::PopID();
  }
  const int rows = ((int)kTracks.size() + cols - 1) / cols;
  l.y += rows * rowH + (rows - 1) * gap + S(40);
}

// Song rows: # / title & artist / collection / like / time. Double-click (or the number) plays.
void TrackTable(ImDrawList* dl, const Fonts& f, Layout& l, const std::vector<int>& rows) {
  const float cap = Fs(f.caption);
  const bool wide = l.w >= S(560);
  const float colCollection = l.x + l.w * 0.56f;
  const float colLike = l.x + l.w - S(92);
  draw::TextTracked(dl, f.caption, cap, {l.x + S(16), l.y}, Ink(ink::kGhost), "#", 0);
  draw::TextTracked(dl, f.caption, cap, {l.x + S(56), l.y}, Ink(ink::kGhost), "TITLE", cap * 0.11f);
  if (wide) draw::TextTracked(dl, f.caption, cap, {colCollection, l.y}, Ink(ink::kGhost), "COLLECTION", cap * 0.11f);
  const float tw = draw::TrackedWidth(f.caption, cap, "TIME", cap * 0.11f);
  draw::TextTracked(dl, f.caption, cap, {l.x + l.w - S(16) - tw, l.y}, Ink(ink::kGhost), "TIME", cap * 0.11f);
  l.y += cap + S(10);
  dl->AddLine({l.x, l.y}, {l.x + l.w, l.y}, Ink(ink::kHairline));
  l.y += S(8);

  const float rowH = S(58);
  for (int i : rows) {
    ImGui::PushID(i);
    const ImVec2 a{l.x, l.y}, b{l.x + l.w, l.y + rowH};
    const Hit row = HitArea("##row", a, b - a, true);
    const bool current = IsCurrent(i);
    const bool selected = g.selected == i;
    const float bg = selected ? ink::kActive : ink::kHover * row.hover;
    if (bg > 0.001f) dl->AddRectFilled(a, b, Ink(bg), S(8));

    // Number, a play glyph on hover, or live bars for the song that is playing.
    const ImVec2 numC{l.x + S(20), l.y + rowH / 2};
    if (current && Playing() && row.hover < 0.5f) {
      draw::Waveform(dl, numC - ImVec2(S(7), 0), S(14), S(2), S(2), 4, Time(), true, Ink(0.9f));
    } else if (row.hover >= 0.5f) {
      draw::DrawIcon(dl, current && Playing() ? Icon::Pause : Icon::Play, numC, S(14), Ink(1));
    } else {
      char n[4];
      snprintf(n, sizeof n, "%d", i + 1);
      const float nw = draw::TextWidth(f.body, Fs(f.body), n);
      dl->AddText(f.body, Fs(f.body), numC - ImVec2(nw / 2, Fs(f.body) / 2), Ink(current ? 1.0f : ink::kMuted), n);
    }

    draw::Cover(dl, {l.x + S(44), l.y + S(9)}, S(40), i, S(5), CoverTime(i));
    const float textX = l.x + S(98);
    const float textW = (wide ? colCollection : colLike) - textX - S(16);
    draw::TextEllipsis(dl, current ? f.medium : f.body, Fs(f.body), {textX, l.y + S(12)}, Ink(current ? 1.0f : 0.93f), kTracks[i].title, textW);
    draw::TextEllipsis(dl, f.detail, Fs(f.detail), {textX, l.y + S(32)}, Ink(ink::kSecondary), kTracks[i].artist, textW);
    if (wide) draw::TextEllipsis(dl, f.detail, Fs(f.detail), {colCollection, l.y + (rowH - Fs(f.detail)) / 2}, Ink(ink::kSecondary), kTracks[i].collection, colLike - colCollection - S(16));

    const bool liked = IsLiked(i);
    if (liked || row.hover > 0.01f) {
      const ImVec2 hc{colLike + S(20), l.y + rowH / 2};
      const Hit heart = HitArea("##like", hc - ImVec2(S(16), S(16)), {S(32), S(32)});
      const float alpha = liked ? 1.0f : (0.45f + 0.55f * heart.hover) * row.hover;
      draw::DrawIcon(dl, liked ? Icon::HeartFilled : Icon::Heart, hc, S(17) * (heart.held ? 0.9f : 1.0f), Ink(alpha));
      if (heart.pressed) ToggleLike(i);
    }
    const std::string time = Clock(g.bridge.Duration(i));
    const float timeW = draw::TextWidth(f.detail, Fs(f.detail), time.c_str());
    dl->AddText(f.detail, Fs(f.detail), {l.x + l.w - S(16) - timeW, l.y + (rowH - Fs(f.detail)) / 2}, Ink(ink::kMuted), time.c_str());

    if (row.pressed) {
      g.selected = i;
      if (ImGui::GetMousePos().x < l.x + S(40)) Activate(i);
    }
    if (row.doubleClicked) g.bridge.Play(i);
    ImGui::PopID();
    l.y += rowH + S(2);
  }
}

void EmptyState(ImDrawList* dl, const Fonts& f, Layout& l, Icon icon, const char* title, const char* body) {
  l.y += S(48);
  const float cx = l.x + l.w / 2;
  draw::DrawIcon(dl, icon, {cx, l.y + S(20)}, S(40), Ink(0.22f));
  l.y += S(60);
  const float tw = draw::TextWidth(f.heading, Fs(f.heading), title);
  dl->AddText(f.heading, Fs(f.heading), {cx - tw / 2, l.y}, Ink(0.9f), title);
  l.y += Fs(f.heading) + S(8);
  const float bw = draw::TextWidth(f.body, Fs(f.body), body);
  dl->AddText(f.body, Fs(f.body), {cx - bw / 2, l.y}, Ink(ink::kSecondary), body);
  l.y += Fs(f.body) + S(40);
}

void DiscoverView(ImDrawList* dl, const Fonts& f, Layout& l) {
  const int cols = l.w >= S(620) ? 2 : 1;
  const float gap = S(18);
  const float cw = (l.w - gap * (cols - 1)) / cols, ch = S(132);
  for (int i = 0; i < (int)kTracks.size(); ++i) {
    ImGui::PushID(i);
    const ImVec2 a{l.x + (i % cols) * (cw + gap), l.y + (i / cols) * (ch + gap)};
    const ImVec2 b = a + ImVec2(cw, ch);
    const Hit hit = HitArea("##feature", a, b - a);
    dl->AddRectFilled(a, b, draw::Mix(theme::kSurface, theme::kSurface2, hit.hover), S(12));
    dl->AddRect(a, b, Ink(ink::kHairline + 0.05f * hit.hover), S(12), 0, S(1));
    draw::Cover(dl, a + ImVec2(S(18), S(18)), ch - S(36), i, S(6), CoverTime(i));
    const float tx = a.x + ch + S(4), tw = b.x - tx - S(48);
    const float cap = Fs(f.caption);
    const std::string coll = [&] { std::string s(kTracks[i].collection); for (char& c : s) c = (char)toupper((unsigned char)c); return s; }();
    draw::TextTracked(dl, f.caption, cap, {tx, a.y + S(26)}, Ink(ink::kFaint), coll.c_str(), cap * 0.11f);
    draw::TextEllipsis(dl, f.heading, Fs(f.heading), {tx, a.y + S(46)}, Ink(1), kTracks[i].title, tw);
    draw::TextEllipsis(dl, f.body, Fs(f.body), {tx, a.y + S(76)}, Ink(ink::kSecondary), kTracks[i].artist, tw);
    draw::DrawIcon(dl, Icon::ArrowUpRight, {b.x - S(28), a.y + S(28)}, S(18), Ink(0.4f + 0.6f * hit.hover));
    if (hit.pressed) Activate(i);
    ImGui::PopID();
  }
  const int rows = ((int)kTracks.size() + cols - 1) / cols;
  l.y += rows * ch + (rows - 1) * gap + S(28);
  dl->AddText(f.detail, Fs(f.detail), {l.x, l.y}, Ink(ink::kFaint), "More music arrives with the full release.");
  l.y += S(40);
}

void MainContent(const Fonts& f, ImVec2 min, ImVec2 max) {
  ImGui::SetCursorScreenPos(min);
  ImGui::BeginChild("##main", max - min, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float pad = S(36);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  Layout l{origin.x + pad, origin.y + S(26), ImGui::GetContentRegionAvail().x - 2 * pad};

  switch (g.tab) {
    case Tab::Home:
      Header(dl, f, l, "Listen now", nullptr);
      HeroCard(dl, f, l);
      SectionTitle(dl, f, l, "Your collection", "4 collections");
      CoverGrid(dl, f, l);
      SectionTitle(dl, f, l, "Recently played", nullptr);
      TrackTable(dl, f, l, {0, 2, 1, 3});
      break;
    case Tab::Discover:
      Header(dl, f, l, "Discover", "Find your frequency.");
      DiscoverView(dl, f, l);
      break;
    case Tab::Library: {
      Header(dl, f, l, "Library", "4 songs");
      TrackTable(dl, f, l, {0, 1, 2, 3});
      break;
    }
    case Tab::Liked: {
      std::vector<int> rows;
      for (int i = 0; i < (int)kTracks.size(); ++i) if (IsLiked(i)) rows.push_back(i);
      char sub[32];
      snprintf(sub, sizeof sub, "%d %s", (int)rows.size(), rows.size() == 1 ? "song" : "songs");
      Header(dl, f, l, "Liked", rows.empty() ? nullptr : sub);
      if (rows.empty()) EmptyState(dl, f, l, Icon::Heart, "Nothing here yet", "Tap the heart to keep a track here.");
      else TrackTable(dl, f, l, rows);
      break;
    }
    case Tab::Search: {
      std::vector<int> rows;
      for (int i = 0; i < (int)kTracks.size(); ++i) if (Matches(kTracks[i], g.query)) rows.push_back(i);
      std::string sub = std::string("Results for \xE2\x80\x9C") + g.query + "\xE2\x80\x9D";
      Header(dl, f, l, "Search", sub.c_str());
      if (rows.empty()) EmptyState(dl, f, l, Icon::Search, "No matches", "Nothing in your library matches that yet.");
      else TrackTable(dl, f, l, rows);
      break;
    }
  }

  ImGui::SetCursorScreenPos({origin.x, l.y});
  ImGui::Dummy({1, S(24)});
  ImGui::EndChild();
}

// --- Now Playing pane -----------------------------------------------------------------------

void NowPlayingPane(ImDrawList* dl, const Fonts& f, ImVec2 min, ImVec2 max) {
  const PlaybackState& st = g.bridge.State();
  dl->AddLine({min.x + 0.5f, min.y}, {min.x + 0.5f, max.y}, Ink(0.045f));
  const float x = min.x + S(20), w = max.x - min.x - S(40);
  float y = min.y + S(20);
  const float cap = Fs(f.caption);
  draw::TextTracked(dl, f.caption, cap, {x, y}, Ink(ink::kGhost), "NOW PLAYING", cap * 0.11f);
  const float vw = draw::TrackedWidth(f.caption, cap, "VIA YOUTUBE", cap * 0.11f);
  draw::TextTracked(dl, f.caption, cap, {x + w - vw, y}, Ink(ink::kGhost), "VIA YOUTUBE", cap * 0.11f);
  y += S(24);

  // The official player sits here, always visible and never below YouTube's 200x200 minimum.
  const float vh = std::max(std::round(w * 9 / 16), S(204));
  dl->AddRectFilled({x - S(1), y - S(1)}, {x + w + S(1), y + vh + S(1)}, theme::kSurface, S(10));
  dl->AddRect({x - S(1), y - S(1)}, {x + w + S(1), y + vh + S(1)}, Ink(ink::kBorder), S(10), 0, S(1));
  g.playerRect = {(LONG)std::round(x), (LONG)std::round(y), (LONG)std::round(x + w), (LONG)std::round(y + vh)};
  y += vh + S(18);

  const int i = st.index;
  draw::TextEllipsis(dl, f.heading, Fs(f.heading), {x, y}, Ink(1), kTracks[i].title, w - S(40));
  const bool liked = IsLiked(i);
  if (IconButton(dl, "##panelike", liked ? Icon::HeartFilled : Icon::Heart, {x + w - S(12), y + Fs(f.heading) / 2}, S(32), S(18), liked ? 1.0f : 0.55f)) ToggleLike(i);
  y += Fs(f.heading) + S(6);
  dl->AddText(f.body, Fs(f.body), {x, y}, Ink(0.62f), kTracks[i].artist);
  y += Fs(f.body) + S(6);
  const char* status = !st.ready ? "Connecting to YouTube\xE2\x80\xA6"
                     : st.state == "buffering" || (st.state == "loading" && Playing()) ? "Buffering\xE2\x80\xA6"
                     : nullptr;
  if (status) dl->AddText(f.detail, Fs(f.detail), {x, y}, Ink(ink::kFaint), status);
  y += S(34);

  draw::TextTracked(dl, f.caption, cap, {x, y}, Ink(ink::kGhost), "UP NEXT", cap * 0.11f);
  const char* mode = st.repeat == "one" ? "Repeating this song" : st.shuffle ? "Shuffled" : st.repeat == "all" ? "Repeating all" : nullptr;
  if (mode) {
    const float mw = draw::TextWidth(f.detail, Fs(f.detail), mode);
    dl->AddText(f.detail, Fs(f.detail), {x + w - mw, y - S(1)}, Ink(ink::kFaint), mode);
  }
  y += S(22);

  const float footer = max.y - S(34);
  dl->PushClipRect({min.x, y}, {max.x, footer - S(8)}, true);
  if (st.upcoming.empty()) {
    dl->AddText(f.detail, Fs(f.detail), {x, y + S(6)}, Ink(ink::kFaint), st.repeat == "off" ? "End of the queue." : "The queue starts over after this song.");
  }
  for (size_t k = 0; k < st.upcoming.size(); ++k) {
    const int t = st.upcoming[k];
    ImGui::PushID((int)k + 100);
    const ImVec2 a{x - S(8), y}, b{x + w + S(8), y + S(52)};
    if (b.y > footer - S(8)) { ImGui::PopID(); break; }
    const Hit hit = HitArea("##next", a, b - a);
    if (hit.hover > 0.001f) dl->AddRectFilled(a, b, Ink(ink::kHover * hit.hover), S(8));
    draw::Cover(dl, {x, y + S(8)}, S(36), t, S(4), -1);
    const float tw = w - S(50) - S(44);
    draw::TextEllipsis(dl, f.body, Fs(f.body), {x + S(48), y + S(9)}, Ink(0.93f), kTracks[t].title, tw);
    draw::TextEllipsis(dl, f.detail, Fs(f.detail), {x + S(48), y + S(28)}, Ink(ink::kSecondary), kTracks[t].artist, tw);
    const std::string time = Clock(g.bridge.Duration(t));
    const float timeW = draw::TextWidth(f.detail, Fs(f.detail), time.c_str());
    dl->AddText(f.detail, Fs(f.detail), {x + w - timeW, y + (S(52) - Fs(f.detail)) / 2}, Ink(ink::kMuted), time.c_str());
    if (hit.pressed) g.bridge.Play(t);
    ImGui::PopID();
    y += S(54);
  }
  dl->PopClipRect();
  dl->AddText(f.detail, Fs(f.detail), {x, footer}, Ink(0.22f), "Songs belong to their rights holders.");
}

// --- Transport bar --------------------------------------------------------------------------

void Transport(ImDrawList* dl, const Fonts& f, ImVec2 min, ImVec2 max) {
  const PlaybackState& st = g.bridge.State();
  const float W = max.x;
  dl->AddRectFilled(min, max, theme::kSurface);
  dl->AddLine({min.x, min.y + 0.5f}, {max.x, min.y + 0.5f}, Ink(ink::kHairline));

  const float cw = std::min(S(620), W - S(2 * 330));
  const float cx = W / 2;
  const int i = st.index;
  const bool playing = Playing();

  // Left: what's playing.
  const float coverS = S(54);
  const ImVec2 coverP{min.x + S(18), min.y + (max.y - min.y - coverS) / 2};
  draw::Cover(dl, coverP, coverS, i, S(6), CoverTime(i));
  const float tx = coverP.x + coverS + S(14);
  const float textRoom = cx - cw / 2 - tx - S(56);
  const float titleW = std::min(draw::TextWidth(f.medium, Fs(f.medium), kTracks[i].title), textRoom);
  draw::TextEllipsis(dl, f.medium, Fs(f.medium), {tx, coverP.y + S(9)}, Ink(1), kTracks[i].title, textRoom);
  draw::TextEllipsis(dl, f.detail, Fs(f.detail), {tx, coverP.y + S(31)}, Ink(ink::kSecondary), kTracks[i].artist, textRoom);
  const bool liked = IsLiked(i);
  if (IconButton(dl, "##barlike", liked ? Icon::HeartFilled : Icon::Heart, {tx + titleW + S(22), coverP.y + S(9) + Fs(f.medium) / 2}, S(30), S(16), liked ? 1.0f : 0.5f)) ToggleLike(i);

  // Centre: transport controls over the progress bar.
  const float cy = min.y + S(32);
  if (IconButton(dl, "##shuffle", Icon::Shuffle, {cx - S(104), cy}, S(34), S(17), ink::kSecondary, st.shuffle)) g.bridge.ToggleShuffle();
  if (IconButton(dl, "##prev", Icon::Previous, {cx - S(54), cy}, S(36), S(19), ink::kBody)) g.bridge.Previous();
  {
    const Hit h = HitArea("##play", {cx - S(21), cy - S(21)}, {S(42), S(42)});
    const float r = S(20) * (h.held ? 0.93f : 1.0f + 0.05f * h.hover);
    dl->AddCircleFilled({cx, cy}, r, Ink(1), 40);
    draw::DrawIcon(dl, playing ? Icon::Pause : Icon::Play, {cx + (playing ? 0 : S(1)), cy}, S(17) * r / S(20), theme::kOnInk);
    if (h.pressed) g.bridge.Toggle();
  }
  if (IconButton(dl, "##next", Icon::Next, {cx + S(54), cy}, S(36), S(19), ink::kBody)) g.bridge.Next();
  if (IconButton(dl, "##repeat", st.repeat == "one" ? Icon::RepeatOne : Icon::Repeat, {cx + S(104), cy}, S(34), S(17), ink::kSecondary, st.repeat != "off")) g.bridge.CycleRepeat();

  const float py = min.y + S(66);
  const float timeW = S(44);
  const float barX = cx - cw / 2 + timeW, barW = cw - 2 * timeW;
  const double duration = std::max(1.0, g.bridge.Duration());
  float fraction = g.seeking ? g.seekFraction : (float)(g.bridge.DisplayTime() / duration);
  bool released = false;
  g.seeking = Slider(dl, "##progress", {barX, py}, barW, fraction, released);
  if (g.seeking) g.seekFraction = fraction;
  if (released) g.bridge.Seek(g.seekFraction * duration);
  const std::string elapsed = Clock(fraction * duration), total = Clock(duration);
  const float ew = draw::TextWidth(f.detail, Fs(f.detail), elapsed.c_str());
  dl->AddText(f.detail, Fs(f.detail), {barX - S(12) - ew, py - Fs(f.detail) / 2}, Ink(ink::kMuted), elapsed.c_str());
  dl->AddText(f.detail, Fs(f.detail), {barX + barW + S(12), py - Fs(f.detail) / 2}, Ink(ink::kMuted), total.c_str());

  // Right: volume.
  const float vw = S(108);
  const float vx = W - S(30) - vw, vy = (min.y + max.y) / 2;
  const bool muted = st.muted || st.volume <= 0.001f;
  if (IconButton(dl, "##mute", muted ? Icon::VolumeMuted : Icon::Volume, {vx - S(22), vy}, S(32), S(18), ink::kBody)) g.bridge.ToggleMute();
  float volume = muted ? 0.0f : st.volume;
  bool volumeReleased = false;
  const bool dragging = Slider(dl, "##volume", {vx, vy}, vw, volume, volumeReleased);
  if (dragging && std::fabs(volume - st.volume) > 0.004f) g.bridge.SetVolume(volume);
  if (volumeReleased) { g.settings.volume = g.bridge.State().volume; SaveSettings(g.settings); }
  const float cap = Fs(f.caption) * 0.9f;
  const float hqW = draw::TrackedWidth(f.caption, cap, "HQ", cap * 0.1f);
  const float hqX = vx - S(56) - hqW;
  if (hqX > cx + cw / 2 + S(16)) {
    draw::TextTracked(dl, f.caption, cap, {hqX, vy - cap / 2}, Ink(ink::kFaint), "HQ", cap * 0.1f);
    dl->AddCircleFilled({hqX + hqW + S(6), vy}, S(1.6f), Ink(0.4f));
  }
}

void ErrorToast(const Fonts& f, float W, float bottom) {
  const PlaybackState& st = g.bridge.State();
  if (st.errorSerial != g.errorSeen) { g.errorSeen = st.errorSerial; g.errorShownAt = ImGui::GetTime(); }
  const double age = ImGui::GetTime() - g.errorShownAt;
  if (age > 6.0 || st.error.empty()) return;
  const float alpha = (float)std::clamp(std::min(age / 0.2, (6.0 - age) / 0.4), 0.0, 1.0);
  g.animating = true;
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float tw = draw::TextWidth(f.body, Fs(f.body), st.error.c_str());
  const ImVec2 size{tw + S(40), S(42)};
  const ImVec2 a{(W - size.x) / 2, bottom - size.y - S(18) + S(6) * (1 - alpha)};
  dl->AddRectFilled(a, a + size, draw::WithAlpha(theme::kSurface2, alpha), size.y / 2);
  dl->AddRect(a, a + size, Ink(0.12f * alpha), size.y / 2, 0, S(1));
  dl->AddText(f.body, Fs(f.body), a + ImVec2(S(20), (size.y - Fs(f.body)) / 2), Ink(0.9f * alpha), st.error.c_str());
}

void Shortcuts() {
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) { g.focusSearch = true; return; }
  if (io.WantTextInput) return;
  const PlaybackState& st = g.bridge.State();
  if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) g.bridge.Toggle();
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) g.bridge.Next();
  else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) g.bridge.Seek(std::min(g.bridge.DisplayTime() + 5, g.bridge.Duration()));
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) g.bridge.Previous();
  else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) g.bridge.Seek(std::max(g.bridge.DisplayTime() - 5, 0.0));
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) g.bridge.SetVolume(st.volume + 0.05f);
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) g.bridge.SetVolume(st.volume - 0.05f);
  if (ImGui::IsKeyPressed(ImGuiKey_L, false)) ToggleLike(st.index);
  if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) && g.selected >= 0) g.bridge.Play(g.selected);
}

} // namespace

void AppInit(HWND hwnd, PlayerHost* host) {
  g.hwnd = hwnd;
  g.settings = LoadSettings();
  g.bridge.Attach(host);
  g.bridge.SetStart(g.settings.index, g.settings.volume);
}

void AppApplyStyle(float dpi) {
  g.dpi = dpi;
  ImGuiStyle& st = ImGui::GetStyle();
  st = ImGuiStyle();
  st.WindowPadding = {0, 0};
  st.WindowBorderSize = 0;
  st.ChildBorderSize = 0;
  st.FramePadding = {S(2), S(6)};
  st.ItemSpacing = {0, 0};
  st.ScrollbarSize = S(9);
  st.ScrollbarRounding = S(8);
  const auto c = [](ImU32 col) { return ImGui::ColorConvertU32ToFloat4(col); };
  ImVec4* colors = st.Colors;
  colors[ImGuiCol_WindowBg] = c(theme::kBg);
  colors[ImGuiCol_ChildBg] = {0, 0, 0, 0};
  colors[ImGuiCol_Text] = {1, 1, 1, 1};
  colors[ImGuiCol_TextDisabled] = c(Ink(ink::kMuted));
  colors[ImGuiCol_FrameBg] = {0, 0, 0, 0};
  colors[ImGuiCol_FrameBgHovered] = {0, 0, 0, 0};
  colors[ImGuiCol_FrameBgActive] = {0, 0, 0, 0};
  colors[ImGuiCol_TextSelectedBg] = c(Ink(0.25f));
  colors[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
  colors[ImGuiCol_ScrollbarGrab] = c(Ink(0.16f));
  colors[ImGuiCol_ScrollbarGrabHovered] = c(Ink(0.3f));
  colors[ImGuiCol_ScrollbarGrabActive] = c(Ink(0.45f));
}

void AppFrame(const Fonts& f, float dpi) {
  g.dpi = dpi;
  g.animating = false;
  const ImGuiIO& io = ImGui::GetIO();
  const float W = io.DisplaySize.x, H = io.DisplaySize.y;

  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize({W, H});
  ImGui::Begin("##som", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
               ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
  ImDrawList* dl = ImGui::GetWindowDrawList();

  const float titleH = S(44), barH = S(92), sideW = S(228);
  const float paneW = std::clamp(W * 0.27f, S(360), S(430));

  Shortcuts();
  TitleBar(dl, f, W, titleH);
  Sidebar(dl, f, {0, titleH}, {sideW, H - barH});
  NowPlayingPane(dl, f, {W - paneW, titleH}, {W, H - barH});
  Transport(dl, f, {0, H - barH}, {W, H});
  MainContent(f, {sideW, titleH}, {W - paneW, H - barH});
  ErrorToast(f, W - paneW + sideW, H - barH);

  ImGui::End();
  if (g.seeking || ImGui::IsMouseDragging(ImGuiMouseButton_Left)) g.animating = true;
}

void AppOnPlayerMessage(const std::string& json) {
  const int before = g.bridge.State().index;
  g.bridge.OnMessage(json);
  if (g.bridge.State().index != before) {
    g.settings.index = g.bridge.State().index;
    SaveSettings(g.settings);
  }
}

void AppOnMediaKey(int cmd) {
  switch (cmd) {
    case APPCOMMAND_MEDIA_PLAY_PAUSE: g.bridge.Toggle(); break;
    case APPCOMMAND_MEDIA_PLAY: if (!g.bridge.ShowPlaying()) g.bridge.Toggle(); break;
    case APPCOMMAND_MEDIA_PAUSE: case APPCOMMAND_MEDIA_STOP: g.bridge.Pause(); break;
    case APPCOMMAND_MEDIA_NEXTTRACK: g.bridge.Next(); break;
    case APPCOMMAND_MEDIA_PREVIOUSTRACK: g.bridge.Previous(); break;
  }
}

void AppShutdown() {
  g.settings.volume = g.bridge.State().volume;
  g.settings.index = g.bridge.State().index;
  SaveSettings(g.settings);
}

const Chrome& AppChrome() { return g.chrome; }
RECT AppPlayerRect() { return g.playerRect; }

int AppIdleWaitMs() {
  if (g.animating || g.seeking) return 0;
  if (g.bridge.ShowPlaying()) return 33; // waveform, floating orbits and progress at ~30 fps
  return 250;
}

} // namespace som
