#define IMGUI_DEFINE_MATH_OPERATORS
#include "kit.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_set>
#include "../gpu.h"
#include "../motion.h"
#include "../text.h"
#include "../util.h"
#include "imgui_internal.h"

namespace som::ui {
namespace {

struct State {
  float scale = 1;
  bool still = false;
  double next = -1;
  const look::Accent* accent = &look::kAccents[0];
  // What the pointer rests on, for its hint.
  ImGuiID touched = 0, resting = 0;
  bool touchedHovered = false;
  Box touchedBox;
  double restingSince = 0;
  std::string hint;
  Box hintBox;
  std::map<std::vector<ImU32>, gpu::Texture> glows;
  ImFont* field = nullptr;
  ImFont* mono = nullptr;
  size_t moreFonts = 0; // how many of kMoreFonts the field font has been given
  std::unordered_set<char32_t> unknown;
  std::vector<Box>* presses = nullptr;
  std::vector<Named>* named = nullptr;
  ImGuiID focusing = 0; // the field the cursor is on its way to
};
State g;

// For what is typed: Inter has Latin, Greek and Cyrillic, and each of these is only opened when something
// it might have is.
constexpr const wchar_t* kMoreFonts[] = {L"segoeui.ttf", L"seguisym.ttf", L"YuGothM.ttc", L"msyh.ttc", L"malgun.ttf", L"LeelawUI.ttf", L"Nirmala.ttc", L"seguiemj.ttf", L"ebrima.ttf", L"msjh.ttc"};

std::wstring WindowsFonts() {
  wchar_t folder[MAX_PATH];
  const UINT n = GetWindowsDirectoryW(folder, MAX_PATH);
  return std::wstring(folder, n) + L"\\Fonts\\";
}

ImFont* AddFont(const std::wstring& path, ImFont* into = nullptr) {
  if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
  ImFontConfig config;
  config.Flags |= ImFontFlags_NoLoadError;
  config.MergeMode = into != nullptr;
  config.DstFont = into;
  return ImGui::GetIO().Fonts->AddFontFromFileTTF(Narrow(path).c_str(), 0, &config);
}

void CoverText(ImFont* font, const std::string& text) {
  for (size_t at = 0; at < text.size();) {
    const char32_t c = text::Next(text, at);
    if (c < 0x250 || c > 0xFFFF || g.unknown.contains(c)) continue;
    while (!font->IsGlyphInFont((ImWchar)c)) {
      if (g.moreFonts == std::size(kMoreFonts)) { g.unknown.insert(c); break; }
      AddFont(WindowsFonts() + kMoreFonts[g.moreFonts++], font);
    }
  }
}

} // namespace

void Init(const std::wstring& fonts) {
  g.field = AddFont(fonts + L"\\Inter-Regular.ttf");
  if (!g.field) g.field = ImGui::GetIO().Fonts->AddFontDefault();
  g.mono = AddFont(WindowsFonts() + L"consola.ttf");
  if (!g.mono) g.mono = g.field;
  ImGui::GetIO().FontDefault = g.field;
}
void Shutdown() { g = {}; }

float S(float points) { return points * g.scale; }
float Scale() { return g.scale; }
void SetScale(float v) { g.scale = v; }
float Snap(float v) { return std::floor(v + 0.5f); }
ImU32 Accent(float alpha) { return g.accent->Color(alpha); }
ImU32 OnAccent() { return g.accent->On(); }
void SetAccent(const look::Accent& accent) { g.accent = &accent; }

bool Seen(const Box& box) {
  const ImVec2 min = Dl()->GetClipRectMin(), max = Dl()->GetClipRectMax();
  return box.x < max.x && box.Right() > min.x && box.y < max.y && box.Bottom() > min.y;
}

// --- Words ---

Style Sys(float size, Weight weight, int lines) {
  Style style;
  style.size = S(size);
  style.weight = weight;
  style.lines = lines;
  return style;
}
Style Aligned(Style style, Align align) { style.align = align; return style; }
Style Digits(Style style) { style.digits = true; return style; }
ImVec2 Text(ImVec2 at, ImU32 color, std::string_view text, const Style& style, float width) { return type::Draw(Dl(), at, color, text, style, width); }
ImVec2 TextIn(const Box& box, ImU32 color, std::string_view text, const Style& style) {
  return Text({box.x, box.y + (box.h - Measure(text, style, box.w).y) / 2}, color, text, style, box.w);
}
void Paragraph(Flow& flow, ImU32 color, std::string_view text, const Style& style) {
  Style whole = style;
  whole.lines = 0;
  flow.y += Text({flow.x, flow.y}, color, text, whole, flow.w).y;
}
void Symbol(Icon icon, ImVec2 center, float size, ImU32 color, Weight weight) { type::Symbol(Dl(), icon, center, S(size), color, weight); }

std::string Count(long long n) {
  static const std::string comma = [] {
    wchar_t s[8] = L",";
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_STHOUSAND, s, 8);
    return Narrow(s);
  }();
  std::string digits = std::to_string(std::abs(n));
  for (int at = (int)digits.size() - 3; at > 0; at -= 3) digits.insert((size_t)at, comma);
  return n < 0 ? "-" + digits : digits;
}
std::string Count(long long n, const char* noun) { return Count(n) + " " + noun + (n == 1 ? "" : "s"); }

// --- Shapes ---

void Fill(const Box& box, ImU32 color, float rounding) {
  if (color >> IM_COL32_A_SHIFT) Dl()->AddRectFilled(box.Min(), box.Max(), color, rounding);
}
void Border(const Box& box, ImU32 color, float rounding, float thickness) {
  const float line = std::max(1.0f, Snap(S(thickness)));
  // ImGui centres a line on its edge, and moves it half a pixel in by itself.
  const float in = (line - 1) / 2;
  Dl()->AddRect(box.Min() + ImVec2(in, in), box.Max() - ImVec2(in, in), color, std::max(0.0f, rounding - in), line);
}
void DashedBorder(const Box& box, ImU32 color, float rounding, float dash) {
  ImDrawList* dl = Dl();
  const Box line = box.Inset(0.5f, 0.5f);
  dl->PathRect(line.Min(), line.Max(), rounding);
  std::vector<ImVec2> path(dl->_Path.begin(), dl->_Path.end());
  dl->PathClear();
  path.push_back(path.front());
  float along = 0; // how far round, for where the dashes fall
  for (size_t i = 0; i + 1 < path.size(); ++i) {
    const ImVec2 from = path[i], by = path[i + 1] - from;
    const float length = std::sqrt(by.x * by.x + by.y * by.y);
    for (float at = 0; at < length;) {
      const float phase = std::fmod(along + at, dash * 2), left = (phase < dash ? dash : dash * 2) - phase, end = std::min(length, at + std::max(left, 0.01f));
      if (phase < dash) dl->AddLine(from + by * (at / length), from + by * (end / length), color, 1.0f);
      at = end;
    }
    along += length;
  }
}
void Hairline(float x, float y, float width, float opacity) { Dl()->AddRectFilled({x, Snap(y)}, {x + width, Snap(y) + 1}, Ink(opacity)); }

void Gradient(const Box& box, ImVec2 from, ImVec2 to, ImU32 first, ImU32 last, float rounding, ImDrawFlags corners) {
  ImDrawList* dl = Dl();
  const int start = dl->VtxBuffer.Size;
  dl->AddRectFilled(box.Min(), box.Max(), IM_COL32_WHITE, rounding, corners);
  const ImVec2 along = to - from;
  const float length = along.x * along.x + along.y * along.y;
  for (int i = start; i < dl->VtxBuffer.Size; ++i) {
    ImDrawVert& v = dl->VtxBuffer[i];
    const ImVec2 d = v.pos - from;
    const float edge = (float)(v.col >> IM_COL32_A_SHIFT) / 255;
    v.col = look::Faded(look::Mix(first, last, length > 0 ? (d.x * along.x + d.y * along.y) / length : 0), edge);
  }
}

void Glow(const Box& box, ImVec2 center, float radius, std::span<const ImU32> stops, float rounding) {
  constexpr int kSide = 128;
  gpu::Texture& texture = g.glows[{stops.begin(), stops.end()}];
  if (!texture) {
    std::vector<ImU32> pixels((size_t)kSide * kSide);
    for (int y = 0; y < kSide; ++y)
      for (int x = 0; x < kSide; ++x) {
        const float dx = (x - 63.5f) / 62, dy = (y - 63.5f) / 62; // the outermost pixels are clear, and go on for ever
        const float at = std::min(1.0f, std::sqrt(dx * dx + dy * dy)) * (float)(stops.size() - 1);
        const size_t i = std::min((size_t)at, stops.size() - 2);
        pixels[(size_t)y * kSide + x] = look::Mix(stops[i], stops[i + 1], at - (float)i);
      }
    texture = gpu::MakeTexture(kSide, kSide, DXGI_FORMAT_R8G8B8A8_UNORM, gpu::Read, pixels.data(), kSide * 4);
  }
  if (!texture) return;
  const float side = radius * kSide / 62;
  const ImVec2 origin = center - ImVec2(side / 2, side / 2) - ImVec2(0.5f, 0.5f);
  Dl()->AddImageRounded(texture.Id(), box.Min(), box.Max(), (box.Min() - origin) / side, (box.Max() - origin) / side, IM_COL32_WHITE, rounding);
}

void Shadow(const Box& box, float rounding, float radius, float offsetY, ImU32 color) { type::Shadow(Dl(), box.Min(), box.Max(), rounding, radius, offsetY, color); }

void Spinner(ImVec2 center, float size, ImU32 color) {
  constexpr int kSpokes = 8;
  const float outer = S(size) / 2, inner = outer * 0.5f;
  const int turn = g.still ? 0 : (int)(Now() * 10) % kSpokes;
  for (int i = 0; i < kSpokes; ++i) {
    const float a = (float)i / kSpokes * 6.2831853f;
    const float age = (float)((turn - i + kSpokes) % kSpokes) / kSpokes;
    const ImVec2 d(std::sin(a), -std::cos(a));
    Dl()->PathLineTo(center + d * inner);
    Dl()->PathLineTo(center + d * outer);
    Dl()->PathStroke(look::Faded(color, 1 - age * 0.8f), std::max(1.0f, S(size) * 0.11f));
  }
  if (!g.still) AnimateAt(10);
}

Group::Group() : dl_(Dl()), from_(dl_->VtxBuffer.Size) {}
void Group::Fade(float opacity) const {
  if (opacity >= 1) return;
  for (int i = from_; i < dl_->VtxBuffer.Size; ++i) dl_->VtxBuffer[i].col = look::Faded(dl_->VtxBuffer[i].col, opacity);
}
void Group::Move(ImVec2 by) const {
  for (int i = from_; i < dl_->VtxBuffer.Size; ++i) dl_->VtxBuffer[i].pos += by;
}
void Group::Scale(ImVec2 about, float by) const {
  if (by == 1) return;
  for (int i = from_; i < dl_->VtxBuffer.Size; ++i) dl_->VtxBuffer[i].pos = about + (dl_->VtxBuffer[i].pos - about) * by;
}

void Group::FadeEnds(const Box& box, float reach) const {
  // Each is four corners, clockwise from the top left. What goes past an edge is cut there, so it is clear by then.
  for (int i = from_; i + 3 < dl_->VtxBuffer.Size; i += 4) {
    ImDrawVert* v = &dl_->VtxBuffer[i];
    const float top = v[0].pos.y, bottom = v[2].pos.y, first = v[0].uv.y, last = v[2].uv.y;
    for (int c = 0; c < 4; ++c) {
      const float y = std::clamp(v[c].pos.y, box.y, box.Bottom());
      if (bottom > top) v[c].uv.y = first + (last - first) * (y - top) / (bottom - top);
      v[c].pos.y = y;
      v[c].col = look::Faded(v[c].col, std::min(y - box.y, box.Bottom() - y) / reach);
    }
  }
}

// --- Movement ---

double Now() { return ImGui::GetTime(); }
bool Still() { return g.still; }
void SetStill(bool still) { g.still = still; }
void WakeIn(double seconds) { g.next = g.next < 0 ? std::max(0.0, seconds) : std::min(g.next, std::max(0.0, seconds)); }
void Animate() { WakeIn(0); }
void AnimateAt(double fps) { WakeIn(1 / fps); }
void ForgetWakes() { g.next = -1; }
double NextFrameIn() { return g.next; }

float Eased::Value() const {
  if (since_ < 0) return to_;
  const float t = (float)(Now() - since_);
  if (t >= seconds_ * (curve_ == Curve::Smooth || curve_ == Curve::Snappy ? 1.6f : 1)) return to_;
  float k = 1;
  switch (curve_) {
  case Curve::EaseOut: k = motion::EaseOut(t / seconds_); break;
  case Curve::EaseInOut: k = motion::EaseInOut(t / seconds_); break;
  case Curve::Smooth: k = motion::Spring(t, seconds_, 1); break;
  case Curve::Snappy: k = motion::Spring(t, seconds_, 0.85f); break;
  }
  return from_ + (to_ - from_) * k;
}
bool Eased::Moving() const { return since_ >= 0 && Value() != to_; }
float Eased::To(float target, Curve curve, float seconds) {
  if (!started_ || g.still) Jump(target);
  else if (target != to_) {
    from_ = Value();
    to_ = target;
    since_ = Now();
    curve_ = curve;
    seconds_ = seconds;
  }
  if (since_ >= 0) {
    if (Value() == to_) since_ = -1;
    else Animate();
  }
  return Value();
}

float Settling(ImGuiID id, float target, float rate) {
  float& v = *ImGui::GetStateStorage()->GetFloatRef(id, target);
  if (v != target) {
    const float next = v + (target - v) * (1 - std::exp(-ImGui::GetIO().DeltaTime * rate));
    v = g.still || std::abs(target - next) < 0.004f ? target : next;
    Animate();
  }
  return v;
}

// --- Pointer ---

Touch Press(ImGuiID id, const Box& box, bool enabled) {
  Touch t;
  const ImRect rect(box.Min(), box.Max());
  g.touched = id;
  g.touchedBox = box;
  g.touchedHovered = false;
  if (!ImGui::ItemAdd(rect, id) || !enabled) return t;
  if (g.presses) g.presses->push_back(box);
  t.clicked = ImGui::ButtonBehavior(rect, id, &t.hovered, &t.held);
  g.touchedHovered = t.hovered;
  return t;
}

namespace {
void Name(const char* id, const Box& box, bool enabled) {
  if (!g.named) return;
  ImRect seen(box.Min(), box.Max());
  seen.ClipWith(ImGui::GetCurrentWindow()->ClipRect);
  if (seen.GetWidth() > 0 && seen.GetHeight() > 0) g.named->push_back({id, {seen.Min.x, seen.Min.y, seen.GetWidth(), seen.GetHeight()}, enabled && !(ImGui::GetItemFlags() & ImGuiItemFlags_Disabled)});
}
} // namespace
void Listen(std::vector<Named>* into) { g.named = into; }

Touch Press(const char* id, const Box& box, bool enabled) {
  Name(id, box, enabled);
  return Press(ImGui::GetID(id), box, enabled);
}

void CollectPresses(std::vector<Box>* into) { g.presses = into; }

bool Over(const Box& box) {
  return ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(box.Min(), box.Max());
}
bool RightClicked(const Box& box) { return ImGui::IsMouseReleased(ImGuiMouseButton_Right) && Over(box); }

void Hint(const char* text) {
  if (!g.touchedHovered) return;
  if (g.resting != g.touched) {
    g.resting = g.touched;
    g.restingSince = Now();
  }
  g.hint = text;
  g.hintBox = g.touchedBox;
}
void DrawHint() {
  constexpr double kDelay = 0.7;
  if (g.hint.empty()) { g.resting = 0; return; }
  const double rested = Now() - g.restingSince;
  if (ImGui::IsMouseDown(0)) g.restingSince = 1e18; // not again until the pointer has been elsewhere
  else if (rested < kDelay) WakeIn(kDelay - rested);
  else {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const Style style = Sys(12);
    const ImVec2 size = Measure(g.hint, style) + ImVec2(S(16), S(9)), window = ImGui::GetIO().DisplaySize;
    Box box{g.hintBox.Center().x - size.x / 2, g.hintBox.Bottom() + S(6), size.x, size.y};
    box.x = std::clamp(box.x, S(6), std::max(S(6), window.x - size.x - S(6)));
    if (box.Bottom() > window.y - S(6)) box.y = g.hintBox.y - size.y - S(6);
    type::Shadow(dl, box.Min(), box.Max(), S(6), S(6), S(2), look::Black(0.4f));
    dl->AddRectFilled(box.Min(), box.Max(), look::kSurface2, S(6));
    dl->AddRect(box.Min(), box.Max(), Ink(0.12f), S(6));
    type::Draw(dl, box.Min() + ImVec2(S(8), S(4)), Ink(0.9f), g.hint, style);
  }
  g.hint.clear();
}

bool Slider(const char* name, const Box& box, float& value, const SliderLook& look, bool enabled, bool* released) {
  const Touch t = Press(name, box, enabled);
  const float knob = S(look.knob), left = box.x + knob / 2, length = std::max(1.0f, box.w - knob);
  if (t.held) value = std::clamp((ImGui::GetIO().MousePos.x - left) / length, 0.0f, 1.0f);
  if (released) *released = ImGui::IsItemDeactivated();
  const float track = S(look.track), at = left + length * std::clamp(value, 0.0f, 1.0f), y = Snap(box.Center().y);
  const float strong = enabled ? look.strong : look.strong * 0.5f;
  const Box line{box.x, y - track / 2, box.w, track};
  Fill(line, Ink(0.16f * strong), track / 2);
  if (at - box.x > track) Fill({line.x, line.y, at - box.x, track}, Accent(strong), track / 2);
  if (enabled) {
    const float r = knob / 2;
    Shadow(Box::Around({at, y}, knob, knob), r, S(1.5f), S(0.5f), look::Black(0.45f));
    Dl()->AddCircleFilled({at, y}, r, IM_COL32_WHITE);
  }
  return t.held;
}

bool Switch(const char* name, ImVec2 at, bool& on, bool enabled) {
  const Box box{at.x, at.y, S(38), S(22)};
  const Touch t = Press(name, box, enabled);
  if (t) on = !on;
  const float k = Settling(ImGui::GetID(name) + 1, on ? 1.0f : 0.0f), dim = enabled ? 1.0f : 0.45f;
  Fill(box, look::Faded(look::Mix(Ink(0.18f), Accent(), k), dim), box.h / 2);
  const float r = S(9);
  const ImVec2 knob(box.x + S(11) + S(16) * k, box.Center().y);
  Shadow(Box::Around(knob, r * 2, r * 2), r, S(1.5f), S(0.5f), look::Black(0.4f * dim));
  // On a white accent a white knob would vanish.
  const ImU32 color = look::Mix(IM_COL32_WHITE, Accent() == IM_COL32_WHITE ? look::kOnInk : IM_COL32_WHITE, k);
  Dl()->AddCircleFilled(knob, r, look::Faded(color, dim));
  return t.clicked;
}

int Segments(const char* name, const Box& box, const std::vector<const char*>& titles, int chosen) {
  const Id scope(name);
  Fill(box, Ink(0.07f), S(7));
  const float each = box.w / (float)titles.size();
  const float at = Settling(ImGui::GetID("at"), (float)chosen);
  const Box pill = Box{box.x + each * at, box.y, each, box.h}.Inset(S(2), S(2));
  Fill(pill, Ink(0.2f), S(6));
  int next = chosen;
  for (int i = 0; i < (int)titles.size(); ++i) {
    const Box part{box.x + each * (float)i, box.y, each, box.h};
    if (Press(titles[(size_t)i], part)) next = i;
    TextIn(part, Ink(i == chosen ? 1 : 0.78f), titles[(size_t)i], Aligned(Sys(13, i == chosen ? Weight::Medium : Weight::Regular), Align::Center));
  }
  return next;
}

float ButtonWidth(const char* title, const ButtonLook& look) {
  return look.width > 0 ? S(look.width) : Snap(Measure(title, Sys(look.size, Weight::Medium)).x + S(look.size * 2 + 2));
}
bool Button(const char* name, ImVec2 at, const char* title, const ButtonLook& look, bool enabled) {
  const Box box{at.x, at.y, ButtonWidth(title, look), S(look.height)};
  const Touch t = Press(name, box, enabled);
  const float dim = enabled ? 1.0f : 0.4f;
  const bool pressed = t.held && t.hovered;
  ImU32 fill = Ink(pressed ? 0.24f : t.hovered ? 0.17f : 0.12f), ink = Ink(0.95f);
  if (look.primary) {
    fill = look::Mix(Accent(), look::Black(1), pressed ? 0.2f : t.hovered ? 0.08f : 0.0f);
    ink = OnAccent();
  }
  if (look.destructive) ink = look::Hex(0xFF6961);
  Fill(box, look::Faded(fill, dim), S(7));
  TextIn(box, look::Faded(ink, dim), title, Aligned(Sys(look.size, Weight::Medium), Align::Center));
  return t.clicked;
}
bool Link(const char* name, ImVec2 at, const std::string& text, const Style& style, ImU32 color, bool enabled) {
  const ImVec2 size = Measure(text, style);
  const Touch t = Press(name, Box{at.x, at.y, size.x, size.y}.Inset(-S(4), -S(4)), enabled);
  Text(at, look::Faded(color, (enabled ? 1 : 0.4f) * Dim(t)), text, style);
  return t.clicked;
}

FieldTouch Field(const char* name, const Box& box, std::string& value, const FieldLook& look) {
  FieldTouch out;
  ImFont* font = look.mono ? g.mono : g.field;
  if (!look.password) CoverText(font, value);
  // ImGui sizes a font by the height of its line, from the top of its tallest letter to the bottom of its lowest.
  constexpr float kInter = 1.21f, kConsolas = 1;
  const float size = S(look.size) * (font == g.mono && g.mono != g.field ? kConsolas : kInter);
  const std::string label = std::string("##") + name;
  if (g.presses) g.presses->push_back(box);
  Name(name, box, look.enabled);
  const bool active = ImGui::GetActiveID() == ImGui::GetID(label.c_str());
  const bool aside = look.right && !active; // shown at the right until it is typed in
  ImGui::PushFont(font, size);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, std::max(0.0f, (box.h - size) / 2)});
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
  for (const ImGuiCol c : {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_NavCursor}) ImGui::PushStyleColor(c, 0);
  ImGui::PushStyleColor(ImGuiCol_Text, aside || look.password ? 0 : Ink(look.enabled ? 0.95f : 0.4f));
  ImGui::PushStyleColor(ImGuiCol_InputTextCursor, Accent());
  ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, Ink(0.25f));
  ImGui::SetCursorScreenPos(box.Min());
  ImGui::SetNextItemWidth(box.w);
  if (look.focus) {
    ImGui::SetKeyboardFocusHere();
    g.focusing = ImGui::GetID(label.c_str());
  }
  ImGui::BeginDisabled(!look.enabled);
  const ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_EnterReturnsTrue | (look.password ? ImGuiInputTextFlags_Password : 0);
  const auto grow = [](ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
      std::string& s = *static_cast<std::string*>(data->UserData);
      s.resize((size_t)data->BufTextLen);
      data->Buf = s.data();
    }
    return 0;
  };
  const std::string before = value;
  out.submitted = ImGui::InputTextEx(label.c_str(), nullptr, value.data(), (int)value.capacity() + 1, {box.w, box.h}, flags, grow, &value);
  out.changed = value != before;
  out.active = ImGui::IsItemActive();
  out.escaped = active && !out.active && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  // All of what is in it is selected, to be typed over. ImGui leaves the cursor where it was if it was the last
  // field typed in, as a playlist's name is each time one is named.
  if (const ImGuiID id = ImGui::GetID(label.c_str()); out.active && g.focusing == id) {
    if (ImGuiInputTextState* state = ImGui::GetInputTextState(id)) state->SelectAll();
    g.focusing = 0;
  }
  if (ImGui::IsItemHovered() && look.enabled) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
  if (look.password && !value.empty()) {
    // Dots, where ImGui has its stars.
    const Clip clip(box);
    const size_t count = text::Length(value);
    const float step = ImGui::CalcTextSize("*").x, whole = step * (float)count;
    const ImGuiInputTextState* state = ImGui::GetInputTextState(ImGui::GetID(label.c_str()));
    float x = aside ? std::max(box.x, box.Right() - whole) : box.x - (state && out.active ? state->Scroll.x : 0);
    for (size_t i = 0; i < count && x < box.Right(); ++i, x += step) Dl()->AddCircleFilled({x + step / 2, box.Center().y}, S(look.size) * 0.16f, Ink(look.enabled ? 0.95f : 0.4f));
  }
  ImGui::EndDisabled();
  ImGui::PopStyleColor(7);
  ImGui::PopStyleVar(2);
  ImGui::PopFont();
  Style style = Sys(look.size);
  if (look.right) style.align = Align::Right;
  if (value.empty()) TextIn(box, Ink(look::ink::kFaint), look.hint, style);
  else if (aside && !look.password) TextIn(box, Ink(look.enabled ? 0.95f : 0.4f), value, style);
  if (out.active) WakeIn(0.3); // the cursor blinks
  return out;
}

// --- Scrolling ---

namespace {

void Glide(Scrolled& s) {
  s.goal = std::clamp(s.goal, 0.0f, s.limit);
  if (s.along) {
    s.at = s.along->To(s.goal, s.curve, s.seconds);
    if (!s.along->Moving()) s.along.reset();
    return;
  }
  if (s.at == s.goal) return;
  s.movedAt = Now();
  s.at += (s.goal - s.at) * (g.still ? 1 : 1 - std::exp(-ImGui::GetIO().DeltaTime * 18));
  if (std::abs(s.goal - s.at) < 0.5f) s.at = s.goal;
  else Animate();
}

} // namespace

float ScrollDown(Scrolled& s, const Box& view, float content) {
  s.limit = std::max(0.0f, content - view.h);
  const ImGuiIO& io = ImGui::GetIO();
  if (io.MouseWheel != 0 && !io.KeyShift && !io.KeyCtrl && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(view.Min(), view.Max(), false)) {
    if (s.along) s.Jump(s.at);
    s.goal -= io.MouseWheel * S(100);
    s.wheeledAt = Now();
  }
  Glide(s);
  return Snap(s.at);
}

void ScrollBar(Scrolled& s, const char* name, const Box& view, float content) {
  if (content <= view.h + 1) return;
  const Box lane{view.Right() - S(12), view.y, S(12), view.h};
  const float height = std::max(S(32), view.h * view.h / content), room = view.h - height - S(4);
  Box bar{lane.x + S(3), view.y + S(2) + (s.limit > 0 ? s.at / s.limit : 0) * room, S(6), height};
  const Touch t = Press(name, {lane.x, bar.y, lane.w, bar.h});
  if (t.held) {
    if (s.grabbed < 0) { s.grabbed = ImGui::GetIO().MousePos.y; s.grabbedAt = s.at; }
    s.Jump(std::clamp(s.grabbedAt + (ImGui::GetIO().MousePos.y - s.grabbed) / std::max(1.0f, room) * s.limit, 0.0f, s.limit));
  } else s.grabbed = -1;
  const bool reached = t.held || Over(lane);
  if (reached) s.movedAt = Now();
  const double quiet = Now() - s.movedAt;
  if (quiet > 1.2) return;
  if (quiet > 0.9) Animate();
  else WakeIn(0.9 - quiet);
  Fill(bar, Ink((reached ? 0.45f : 0.3f) * (float)std::min(1.0, (1.2 - quiet) / 0.3)), bar.w / 2);
}

float ScrollAcross(Scrolled& s, const char* name, const Box& view, float content, float stop) {
  s.limit = std::max(0.0f, content - view.w);
  const ImGuiIO& io = ImGui::GetIO();
  const ImGuiID id = ImGui::GetID(name);
  const auto rest = [&](float x) { return stop > 0 && x < s.limit - 1 ? std::round(x / stop) * stop : x; };
  if (s.dragging) {
    const float along = io.MousePos.x - s.grabbed;
    if (io.MouseDown[0]) {
      ImGui::SetActiveID(id, ImGui::GetCurrentWindow());
      ImGui::KeepAliveID(id);
      s.Jump(std::clamp(s.grabbedAt - along, 0.0f, s.limit));
    } else { // let go: it carries on a little
      s.dragging = false;
      s.goal = rest(std::clamp(s.at - io.MouseDelta.x * 8, 0.0f, s.limit));
      if (ImGui::GetActiveID() == id) ImGui::ClearActiveID();
    }
  } else if (Over(view) && s.limit > 0) {
    if (io.MouseClicked[0]) { s.grabbed = io.MousePos.x; s.grabbedAt = s.at; }
    const float wheel = io.MouseWheelH + (io.KeyShift ? io.MouseWheel : 0);
    if (wheel != 0) { s.goal = std::clamp(s.goal - wheel * S(120), 0.0f, s.limit); s.wheeledAt = Now(); }
  }
  if (!io.MouseDown[0]) s.grabbed = -1;
  if (!s.dragging && s.grabbed >= 0 && std::abs(io.MousePos.x - s.grabbed) > S(6)) {
    s.dragging = true;
    ImGui::ClearActiveID(); // what was pressed was the start of a drag
  }
  if (stop > 0 && s.wheeledAt > 0) { // the wheel has stopped
    const double quiet = Now() - s.wheeledAt;
    if (quiet < 0.15) WakeIn(0.15 - quiet);
    else { s.goal = rest(s.goal); s.wheeledAt = -10; }
  }
  Glide(s);
  return Snap(s.at);
}

} // namespace som::ui
