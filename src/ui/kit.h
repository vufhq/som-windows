#pragma once
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "imgui.h"
#include "../look.h"
#include "../type.h"

// What the screens are made of: places and words, buttons, sliders and fields, scrolling, and movement.
// Sizes in the screens are the Mac app's, in points; S() turns them into pixels.
namespace som::ui {

using type::Align;
using type::Icon;
using type::Style;
using type::Weight;
using look::Ink;

// Pixels for `points`: one each at 96 DPI.
float S(float points);
float Scale();
void SetScale(float pixelsPerPoint);
// `value`, on a whole pixel.
float Snap(float value);
// The listener's accent (white unless changed in Settings), and what is legible on it.
ImU32 Accent(float alpha = 1);
ImU32 OnAccent();
void SetAccent(const look::Accent& accent);

struct Box {
  float x = 0, y = 0, w = 0, h = 0;
  float Right() const { return x + w; }
  float Bottom() const { return y + h; }
  ImVec2 Min() const { return {x, y}; }
  ImVec2 Max() const { return {x + w, y + h}; }
  ImVec2 Center() const { return {x + w / 2, y + h / 2}; }
  bool Contains(ImVec2 p) const { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }
  bool Meets(const Box& o) const { return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h; }
  Box Inset(float dx, float dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
  static Box Around(ImVec2 center, float w, float h) { return {center.x - w / 2, center.y - h / 2, w, h}; }
};

// Goes down a page: what is laid out next starts at `y`.
struct Flow {
  float x = 0, y = 0, w = 0;
  void Gap(float points) { y += S(points); }
  Box Take(float height) { const Box b{x, y, w, height}; y += height; return b; }
};

inline ImDrawList* Dl() { return ImGui::GetWindowDrawList(); }
// Whether any of it can be seen where drawing is clipped to now.
bool Seen(const Box& box);

// --- Words ------------------------------------------------------------------------------------------

// The Mac's .system(size:weight:).
Style Sys(float size, Weight weight = Weight::Regular, int lines = 1);
Style Aligned(Style style, Align align);
Style Digits(Style style); // figures all one width
// The Mac's SomFont.
namespace font {
inline Style Body(int lines = 1) { return Sys(15, Weight::Regular, lines); }
inline Style Medium(int lines = 1) { return Sys(15, Weight::Medium, lines); }
inline Style Detail(int lines = 1) { return Sys(13, Weight::Regular, lines); }
inline Style Caption() { return Sys(11, Weight::Medium); }
inline Style Heading(int lines = 1) { return Sys(21, Weight::Semibold, lines); }
inline Style Title(int lines = 1) { return Sys(29, Weight::Semibold, lines); }
inline Style Wordmark() { return Sys(17, Weight::Medium); }
}
ImVec2 Text(ImVec2 at, ImU32 color, std::string_view text, const Style& style, float width = FLT_MAX);
using type::Measure;
// Halfway down the box, and across it as the style is aligned.
ImVec2 TextIn(const Box& box, ImU32 color, std::string_view text, const Style& style);
// Over as many lines as it takes, moving `flow` past it.
void Paragraph(Flow& flow, ImU32 color, std::string_view text, const Style& style);
void Symbol(Icon icon, ImVec2 center, float size, ImU32 color, Weight weight = Weight::Regular);

std::string Count(long long n);                                  // "1,248"
std::string Count(long long n, const char* noun);                // "1 song", "1,248 songs"

// --- Shapes -----------------------------------------------------------------------------------------

void Fill(const Box& box, ImU32 color, float rounding = 0);
// A line just inside the edge, as SwiftUI's strokeBorder draws it.
void Border(const Box& box, ImU32 color, float rounding, float thickness = 1);
void DashedBorder(const Box& box, ImU32 color, float rounding, float dash); // one pixel wide, `dash` on and off
void Hairline(float x, float y, float width, float opacity = look::ink::kHairline);
// From one colour at `from` to another at `to`, which lie on its edges or outside it.
void Gradient(const Box& box, ImVec2 from, ImVec2 to, ImU32 first, ImU32 last, float rounding = 0, ImDrawFlags corners = 0);
inline void GradientDown(const Box& box, ImU32 top, ImU32 bottom, float rounding = 0, ImDrawFlags corners = 0) {
  Gradient(box, box.Min(), {box.x, box.Bottom()}, top, bottom, rounding, corners);
}
// Rings of colour around `center`, evenly spaced out to `radius`, inside the box.
void Glow(const Box& box, ImVec2 center, float radius, std::span<const ImU32> stops, float rounding = 0);
void Shadow(const Box& box, float rounding, float radius, float offsetY, ImU32 color);
void Spinner(ImVec2 center, float size, ImU32 color = Ink(look::ink::kMuted));

// What was drawn since it was made can be faded, moved or scaled as one.
class Group {
public:
  Group();
  void Fade(float opacity) const;
  void Move(ImVec2 by) const;
  void Scale(ImVec2 about, float by) const;
  // Fades it out towards the top and bottom of `box`, over `reach` pixels of each. For words and pictures.
  void FadeEnds(const Box& box, float reach) const;

private:
  ImDrawList* dl_;
  int from_;
};

// --- Movement ---------------------------------------------------------------------------------------

double Now();
// Windows' "Animation effects" are off: things change at once, and nothing moves by itself.
bool Still();
void SetStill(bool still);
// Asks for another frame: as soon as the display takes one, at `fps`, or after a while. Without any, nothing
// is drawn until something happens.
void Animate();
void AnimateAt(double fps);
void WakeIn(double seconds);
void ForgetWakes();   // as a frame begins
double NextFrameIn(); // seconds; negative when nothing was asked for

enum class Curve { EaseOut, EaseInOut, Smooth, Snappy };
// A value that eases to where it is sent, as SwiftUI's .animation(_:value:) does.
class Eased {
public:
  Eased() = default;
  explicit Eased(float value) : from_(value), to_(value), started_(true) {}
  float To(float target, Curve curve, float seconds);
  void Jump(float value) { from_ = to_ = value; since_ = -1; started_ = true; }
  float Value() const;
  float Target() const { return to_; }
  bool Moving() const;

private:
  float from_ = 0, to_ = 0, seconds_ = 0;
  double since_ = -1;
  Curve curve_ = Curve::EaseOut;
  bool started_ = false;
};

// A number kept under `id` that eases to `target`, for what a control remembers by itself.
float Settling(ImGuiID id, float target, float rate = 22);

// --- Pointer ----------------------------------------------------------------------------------------

struct Touch {
  bool hovered = false, held = false, clicked = false;
  explicit operator bool() const { return clicked; }
};
Touch Press(const char* id, const Box& box, bool enabled = true);
Touch Press(ImGuiID id, const Box& box, bool enabled = true);
// Where the pointer can do something goes into the list too, while there is one: the parts of the title bar the
// window can't be dragged by.
void CollectPresses(std::vector<Box>* into);
// Every control by name, with the part of it that can be seen, for the tests.
struct Named { std::string id; Box box; bool enabled; };
void Listen(std::vector<Named>* into);
// Whether the pointer is over it, whatever else is there too.
bool Over(const Box& box);
bool RightClicked(const Box& box);
// How much a held button's label dims, as the Mac's plain buttons do.
inline float Dim(const Touch& t) { return t.held && t.hovered ? 0.7f : 1.0f; }
void Hint(const char* text); // over the last Press, after a moment
void DrawHint();             // over everything, as the frame ends

// Drags `value` (0…1) along a slider; true while it is held. `released` is set as it is let go.
struct SliderLook { float track = 4, knob = 14; float strong = 1; };
bool Slider(const char* id, const Box& box, float& value, const SliderLook& look = {}, bool enabled = true, bool* released = nullptr);
bool Switch(const char* id, ImVec2 at, bool& on, bool enabled = true); // 38×22 points, its top left at `at`
int Segments(const char* id, const Box& box, const std::vector<const char*>& titles, int chosen);
// A round-cornered button with a word on it, as the Mac's forms have. Returns its width.
struct ButtonLook { bool primary = false, destructive = false; float height = 28, width = 0, size = 13; };
bool Button(const char* id, ImVec2 at, const char* title, const ButtonLook& look = {}, bool enabled = true);
float ButtonWidth(const char* title, const ButtonLook& look = {});
bool Link(const char* id, ImVec2 at, const std::string& text, const Style& style, ImU32 color, bool enabled = true);

struct FieldLook {
  const char* hint = "";
  bool password = false, mono = false, enabled = true, focus = false; // `focus` puts the cursor in it
  float size = 15;
  bool right = false;
};
struct FieldTouch { bool changed = false, submitted = false, active = false, escaped = false; }; // `escaped`: left with Esc
FieldTouch Field(const char* id, const Box& box, std::string& value, const FieldLook& look = {});
// Once ImGui's context is made, with the folder Inter is in; and before it goes.
void Init(const std::wstring& fonts);
void Shutdown();

// --- Scrolling --------------------------------------------------------------------------------------

// Where a scrolling place is, and where it is heading.
struct Scrolled {
  float at = 0, goal = 0, limit = 0;
  double movedAt = -10, wheeledAt = -10;
  float grabbed = -1;     // where the bar, or a shelf, was taken hold of
  float grabbedAt = 0;
  bool dragging = false;
  std::optional<Eased> along; // while it is being taken somewhere with a curve of its own
  Curve curve = Curve::Snappy;
  float seconds = 0;
  void Jump(float y) { at = goal = y; along.reset(); }
  // Takes it there as SwiftUI's withAnimation does.
  void Ease(float y, Curve by, float over) { along = Eased(at); goal = y; curve = by; seconds = over; }
};
// Moves it by the wheel, and says how far down it is. `content` is how tall it all is, from the last frame.
float ScrollDown(Scrolled& s, const Box& view, float content);
// The bar over its right edge, while it moves or the pointer is near.
void ScrollBar(Scrolled& s, const char* id, const Box& view, float content);
// A row that goes sideways: with a touchpad, with Shift and the wheel, or by dragging it.
// It comes to rest at a multiple of `stop`, when there is one.
float ScrollAcross(Scrolled& s, const char* id, const Box& view, float content, float stop = 0);

// Everything inside is clipped to `box`, drawing and pointer both.
class Clip {
public:
  explicit Clip(const Box& box) { ImGui::PushClipRect(box.Min(), box.Max(), true); }
  ~Clip() { ImGui::PopClipRect(); }
  Clip(const Clip&) = delete;
};
class Id {
public:
  explicit Id(const char* id) { ImGui::PushID(id); }
  explicit Id(int64_t id) { ImGui::PushID((void*)(intptr_t)id); }
  ~Id() { ImGui::PopID(); }
  Id(const Id&) = delete;
};

// Something worked out from what `key` stands for, kept until that changes.
template <class T, class K> class Kept {
public:
  template <class F> const T& Get(const K& key, F&& make) {
    if (!value_ || !(key == key_)) { key_ = key; value_ = make(); }
    return *value_;
  }
  void Forget() { value_.reset(); }

private:
  std::optional<T> value_;
  K key_{};
};

} // namespace som::ui
