#define IMGUI_DEFINE_MATH_OPERATORS
#include "menu.h"
#include <algorithm>
#include "imgui_internal.h"

namespace som::ui {
namespace {

constexpr float kRow = 26, kLine = 9, kPad = 5, kIcon = 24;
Style Title() { return Sys(13); }
float HeightOf(const MenuItem& m) { return S(m.line ? kLine : kRow); }

} // namespace

void Menus::Open(std::vector<MenuItem> items, const Box& under) {
  if (items.empty()) return;
  items_ = std::move(items);
  levels_.clear();
  levels_.push_back({&items_, under, false});
  openedAt_ = Now();
}

void Menus::Place(Level& level) const {
  bool icons = false, marks = false;
  float words = 0, height = S(kPad) * 2;
  for (const MenuItem& m : *level.items) {
    height += HeightOf(m);
    if (m.line) continue;
    icons |= m.icon.has_value();
    marks |= m.checked;
    float width = Measure(m.title, Title()).x;
    if (!m.shortcut.empty()) width += S(28) + Measure(m.shortcut, Title()).x;
    if (!m.more.empty()) width += S(24);
    words = std::max(words, width);
  }
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  const float edge = S(8);
  Box& box = level.box;
  box.w = std::clamp(words + S(20) + (icons || marks ? S(kIcon) : 0) + S(kPad) * 2, S(180), S(380));
  box.h = std::min(height, window.y - edge * 2);
  if (level.beside) {
    box.x = level.from.Right() - S(2);
    if (box.Right() > window.x - edge) box.x = level.from.x - box.w + S(2);
    box.y = level.from.y - S(kPad);
  } else {
    box.x = level.from.x;
    if (level.from.w > 0 && box.Right() > window.x - edge) box.x = level.from.Right() - box.w;
    box.y = level.from.Bottom() + (level.from.h > 0 ? S(4) : 0);
    if (box.Bottom() > window.y - edge && level.from.y - box.h - S(4) >= edge) box.y = level.from.y - box.h - (level.from.h > 0 ? S(4) : 0);
  }
  box.x = Snap(std::clamp(box.x, edge, std::max(edge, window.x - box.w - edge)));
  box.y = Snap(std::clamp(box.y, edge, std::max(edge, window.y - box.h - edge)));
}

void Menus::Choose(size_t level, int item) {
  MenuItem& m = (*levels_[level].items)[(size_t)item];
  if (!m.enabled || m.line) return;
  if (!m.more.empty()) return OpenMore(level, item);
  chosen_ = m.act;
  levels_.clear();
}

void Menus::OpenMore(size_t level, int item) {
  levels_.resize(level + 1);
  Level& l = levels_[level];
  l.open = item;
  MenuItem& m = (*l.items)[(size_t)item];
  if (m.more.empty() || !m.enabled) { l.open = -1; return; }
  float y = l.box.y + S(kPad) - l.scroll.at;
  for (int i = 0; i < item; ++i) y += HeightOf((*l.items)[(size_t)i]);
  const Box row{l.box.x, y, l.box.w, HeightOf(m)};
  levels_.push_back({&m.more, row, true}); // `l` may have moved
}

bool Menus::Keys() {
  const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key); };
  Level& l = levels_.back();
  const int count = (int)l.items->size();
  const auto step = [&](int by) {
    int at = l.hot < 0 && by < 0 ? count : l.hot;
    for (int tries = 0; tries < count; ++tries) {
      at = (at + by + count) % count;
      if ((*l.items)[(size_t)at].line || !(*l.items)[(size_t)at].enabled) continue;
      l.hot = at;
      l.since = 1e18; // keys open what is beside it only when asked
      return;
    }
  };
  if (pressed(ImGuiKey_Escape)) { levels_.pop_back(); if (!levels_.empty()) levels_.back().open = -1; return true; }
  if (pressed(ImGuiKey_DownArrow)) step(1);
  if (pressed(ImGuiKey_UpArrow)) step(-1);
  if (pressed(ImGuiKey_LeftArrow) && levels_.size() > 1) { levels_.pop_back(); levels_.back().open = -1; return true; }
  const bool right = pressed(ImGuiKey_RightArrow), enter = pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) || pressed(ImGuiKey_Space);
  if (l.hot >= 0 && (enter || (right && !(*l.items)[(size_t)l.hot].more.empty()))) {
    const size_t deep = levels_.size();
    Choose(deep - 1, l.hot);
    if (levels_.size() > deep) levels_.back().hot = 0;
    return true;
  }
  return false;
}

void Menus::DrawLevel(size_t index) {
  Place(levels_[index]);
  Level& l = levels_[index];
  const ImGuiIO& io = ImGui::GetIO();
  const float rounding = S(10);
  Shadow(l.box, rounding, S(16), S(6), look::Black(0.45f));
  Fill(l.box, look::kSurface2, rounding);
  Border(l.box, Ink(0.12f), rounding);

  float height = S(kPad) * 2;
  bool icons = false;
  for (const MenuItem& m : *l.items) { height += HeightOf(m); icons |= m.icon || m.checked; }
  if (height > l.box.h && l.box.Contains(io.MousePos)) l.scroll.goal -= io.MouseWheel * S(kRow * 2);
  l.scroll.limit = std::max(0.0f, height - l.box.h);
  l.scroll.Jump(std::clamp(l.scroll.goal, 0.0f, l.scroll.limit));

  const Clip clip(l.box);
  // The pointer is this menu's unless one opened from it lies over it.
  const bool mine = l.box.Contains(io.MousePos) && (index + 1 == levels_.size() || !levels_[index + 1].box.Contains(io.MousePos));
  const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
  float y = l.box.y + S(kPad) - l.scroll.at;
  for (int i = 0; i < (int)l.items->size(); ++i) {
    const MenuItem& m = (*l.items)[(size_t)i];
    const Box row{l.box.x + S(kPad), y, l.box.w - S(kPad) * 2, HeightOf(m)};
    y += row.h;
    if (m.line) { Fill({row.x + S(6), Snap(row.Center().y), row.w - S(12), 1}, Ink(0.14f)); continue; }
    if (mine && row.Contains(io.MousePos) && (moved || io.MouseClicked[0]) && l.hot != i) { l.hot = i; l.since = Now(); }
    const bool lit = m.enabled && (l.hot == i || l.open == i);
    if (lit) Fill(row, Ink(0.14f), S(6));
    const ImU32 ink = m.enabled ? m.destructive ? look::Hex(0xFF7B74) : Ink(0.95f) : Ink(0.32f);
    float x = row.x + S(10);
    if (icons) {
      if (m.checked) Symbol(Icon::Checkmark, {x + S(6), row.Center().y}, 11, ink, Weight::Semibold);
      else if (m.icon) Symbol(*m.icon, {x + S(7), row.Center().y}, 13, ink);
      x += S(kIcon);
    }
    float right = row.Right() - S(10);
    if (!m.more.empty()) { Symbol(Icon::ChevronRight, {right - S(3), row.Center().y}, 10, look::Faded(ink, 0.7f), Weight::Semibold); right -= S(16); }
    if (!m.shortcut.empty()) {
      const float w = Measure(m.shortcut, Title()).x;
      TextIn({right - w, row.y, w, row.h}, look::Faded(ink, 0.55f), m.shortcut, Title());
      right -= w + S(20);
    }
    TextIn({x, row.y, right - x, row.h}, ink, m.title, Title());
    if (mine && row.Contains(io.MousePos) && io.MouseReleased[0] && Now() - openedAt_ > 0.05) {
      l.hot = i;
      return Choose(index, i);
    }
  }
  // What the pointer rests on opens what is beside it, or closes what another had open.
  if (mine && l.hot >= 0 && l.hot != l.open) {
    const double rested = Now() - l.since;
    if (rested < 0) return;
    if (rested < 0.15) WakeIn(0.15 - rested);
    else if (!(*l.items)[(size_t)l.hot].more.empty()) OpenMore(index, l.hot);
    else if (l.open >= 0) { l.open = -1; levels_.resize(index + 1); }
  }
  if (!mine && moved && index + 1 == levels_.size() && l.since < 1e17) l.hot = -1;
}

void Menus::Draw() {
  if (levels_.empty()) return;
  const ImGuiIO& io = ImGui::GetIO();
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##menus", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
  Press("away", {0, 0, io.DisplaySize.x, io.DisplaySize.y}); // nothing underneath hears of it
  if (!Keys()) {
    for (size_t i = 0; i < levels_.size(); ++i) DrawLevel(i);
    if (!levels_.empty() && (io.MouseClicked[0] || io.MouseClicked[1]) && Now() > openedAt_ &&
        std::none_of(levels_.begin(), levels_.end(), [&](const Level& l) { return l.box.Contains(io.MousePos); }))
      levels_.clear();
  }
  ImGui::End();
  if (levels_.empty()) Animate();
  if (const auto act = std::exchange(chosen_, {})) act();
}

} // namespace som::ui
