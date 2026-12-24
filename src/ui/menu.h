#pragma once
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "kit.h"

namespace som::ui {

struct MenuItem {
  std::string title;
  std::optional<Icon> icon;
  std::function<void()> act;
  bool enabled = true, destructive = false, checked = false;
  std::string shortcut;       // shown at the right; it is Commands that listens for it
  std::vector<MenuItem> more; // opens beside it
  bool line = false;          // only a divider
  static MenuItem Line() { MenuItem m; m.line = true; return m; }
};

// Song menus, the "…" menus and the one in the title bar: one is open at a time, over everything.
class Menus {
public:
  // Under a button, or at the pointer.
  void Open(std::vector<MenuItem> items, const Box& under);
  void Open(std::vector<MenuItem> items) { Open(std::move(items), Box{ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y, 0, 0}); }
  bool IsOpen() const { return !levels_.empty(); }
  void Close() { levels_.clear(); }
  void Draw(); // and takes the pointer and keys, while one is open
  const std::vector<MenuItem>& Items() const { return items_; }

private:
  struct Level {
    std::vector<MenuItem>* items;
    Box from;       // what it opened from: it goes under it, or beside it
    bool beside;
    int hot = -1;   // the item the pointer or the arrow keys are on
    int open = -1;  // the one whose `more` is showing
    double since = 0;
    Scrolled scroll;
    Box box{};
  };
  void Place(Level& level) const;
  void DrawLevel(size_t index);
  void Choose(size_t level, int item);
  void OpenMore(size_t level, int item);
  bool Keys();
  std::vector<MenuItem> items_;
  std::vector<Level> levels_;
  double openedAt_ = 0;
  std::function<void()> chosen_;
};

} // namespace som::ui
