#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include "../app_model.h"
#include "../seersucker.h"
#include "../shell.h"
#include "../smoke.h"
#include "dialog.h"
#include "kit.h"
#include "menu.h"

namespace som::ui {

// What the window can do for the interface. The tests pass their own.
struct Host {
  std::function<void()> minimize, toggleMaximize, close, toggleFullScreen;
  std::function<void(const std::string& url)> open; // in the browser
  bool maximized = false, fullScreen = false;
  bool saver = false; // Windows is saving the battery: the smoke draws at half the rate
};

// What every part of the interface is given.
struct Ui {
  Ui(AppModel& app, Host host) : app(app), host(std::move(host)) {}
  Ui(const Ui&) = delete;

  AppModel& app;
  Shell shell;
  Host host;
  Menus menus;
  Dialogs dialogs;
  Smoke smoke; // behind Home and the sign-in screen
  bool settingsOpen = false;
  bool filledByPlayer = false; // F11 filled the screen with the full player: closing it leaves full screen
  bool focusSearch = false; // put the cursor in the toolbar's search field, if the page has one

  void Go(Route route) { shell.Push(std::move(route)); }
  // Only web pages: a playlist's or server's own words must never start anything else.
  void Browse(const std::string& url) const;

  // What of a playlist, or of the listener's own songs, is on the music server. Worked out once for each
  // change to either.
  struct Shown { std::vector<Song> songs, covers; };
  const Shown& ShownOf(const Playlist& playlist);
  struct Mine { std::vector<Song> liked, recent; std::vector<Album> recentAlbums; };
  const Mine& MineOnServer();
  // A genre card's moving dots, one for each genre.
  Seersucker& DotsOf(const std::string& genre);

  int glass = 0; // the next pane of glass, counted from the first in each frame

private:
  // Changes whenever what is on the server does.
  struct Basis { int songs = -1, server = -1; bool setUp = false; bool operator==(const Basis&) const = default; };
  Basis BasisOf(int songs) const { return {songs, app.serverIndex.Revision(), app.serverIndex.GetState() != ServerIndex::State::NotSetUp}; }
  std::unordered_map<Uuid, Shown> shown_;
  Basis shownFor_;
  Kept<Mine, Basis> mine_;
  std::unordered_map<std::string, Seersucker> dots_;
};

// A long list or a grid, of which only the rows that can be seen are laid out: the others are taken to be as
// tall as they were last, or `estimate`.
class Rows {
public:
  // `height(i)` and what it is drawn into are in pixels, `gap` in points. `draw(i, box)` draws one.
  template <class H, class D> void Draw(Flow& flow, size_t count, float gap, float estimate, H&& height, D&& draw) {
    if (heights_.size() != count || width_ != flow.w) {
      heights_.assign(count, -1);
      width_ = flow.w;
    }
    const float top = Dl()->GetClipRectMin().y, bottom = Dl()->GetClipRectMax().y;
    for (size_t i = 0; i < count; ++i) {
      if (i > 0) flow.Gap(gap);
      float h = heights_[i] < 0 ? estimate : heights_[i];
      if (flow.y < bottom && flow.y + h > top) {
        h = heights_[i] = height(i);
        draw(i, Box{flow.x, flow.y, flow.w, h});
      }
      flow.y += h;
    }
  }

private:
  std::vector<float> heights_;
  float width_ = 0;
};

// One of the window's pages. It is made when it is opened, and keeps its own state until it is closed.
class Page {
public:
  virtual ~Page() = default;
  // Each time it comes to the front: opened, or gone back to.
  virtual void Appear(Ui&) {}
  // What scrolls, from the top of `flow` down.
  virtual void Draw(Ui& ui, Flow& flow) = 0;
  // Behind that, over all of the page's part of the window.
  virtual void Behind(Ui&, const Box&) {}
  // A bar of its own that stays under the toolbar: how much of it is out now, in points, and what is in it.
  virtual float BarHeight(Ui&) { return 0; }
  virtual void Bar(Ui&, const Box&) {}
  // Its own button in the toolbar, in `box`.
  virtual bool HasButton(Ui&) { return false; }
  virtual void Button(Ui&, const Box&) {}
  // What its search field in the toolbar says while it is empty; null when it has none.
  virtual const char* SearchHint() const { return nullptr; }
  virtual void Submitted(Ui&) {}

  std::string search;
  Scrolled scroll;
  float content = 0;       // how tall it was
  Box view{};              // where it shows, between the toolbar and the player bar
  Scrolled& Shelf(const std::string& name) { return shelves_[name]; }

private:
  std::map<std::string, Scrolled> shelves_;
};

std::unique_ptr<Page> MakePage(const Shell::Section& section);
std::unique_ptr<Page> MakePage(const Route& route);

} // namespace som::ui
