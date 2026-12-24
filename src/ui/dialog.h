#pragma once
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include "../model.h"
#include "../playlist.h"
#include "kit.h"

namespace som {
class AppModel;
}

namespace som::ui {

// A question with one thing to do and Cancel.
struct Question {
  std::string title, message, action;
  std::function<void()> confirmed;
  bool destructive = true;
};

// What asks something of the listener, in the middle of the window over everything else.
class Dialogs {
public:
  void Ask(Question question) { Show(std::move(question)); }
  void NewPlaylist(std::vector<Song> songs = {}) { Show(Editor{{}, std::move(songs)}); }
  void RenamePlaylist(const AppModel& app, const Uuid& id);
  void DeletePlaylist(AppModel& app, const Uuid& id, std::function<void()> deleted = {});
  bool IsOpen() const { return open_.index() != 0; }
  void Close() { open_ = {}; }
  void Draw(AppModel& app); // and takes the pointer and keys, while one is open

private:
  // Naming a new playlist, which starts with `songs`, or renaming one.
  struct Editor { std::optional<Uuid> renaming; std::vector<Song> songs; };
  using Open = std::variant<std::monostate, Question, Editor>;
  void Show(Open open);
  void Commit(AppModel& app);
  Open open_;
  std::string name_, description_;
  double openedAt_ = 0;
  float height_ = 0;
  int focus_ = 0; // the field to put the cursor in: 1 or 2
};

} // namespace som::ui
