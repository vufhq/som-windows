#pragma once
#include <array>
#include "../backdrop.h"
#include "../lyrics.h"
#include "parts.h"

// The player bar, the side panel, the full player and Settings.
namespace som::ui {

// The transport that is always there: what plays and where it is, in a capsule of glass.
class PlayerBar {
public:
  static constexpr float kHeight = 60, kMaxWidth = 820;
  void Draw(Ui& ui, const Box& box);

private:
  void NowPlaying(Ui& ui, const Song& song, const Box& box);
  bool scrubbing_ = false;
  float at_ = 0; // where it has been dragged to, 0…1
  int64_t song_ = 0;
};

// Asks for the current song's lyrics when it changes, and follows it.
class LyricsFeed {
public:
  ~LyricsFeed() { loading_.Cancel(); }
  // True when it is another song than last time.
  bool Follow(Ui& ui, const Song& song);
  static void Retry(Ui& ui, const Song& song);
  void Forget() { loading_.Cancel(); song_ = 0; }

private:
  int64_t song_ = 0;
  CancelToken loading_;
};

// Up Next: the current song, what comes after it, in an order that can be changed, and autoplay.
class QueueList {
public:
  void Draw(Ui& ui, const Box& view);

private:
  Scrolled scroll_;
  Rows rows_;
  Reorder reorder_;
  float content_ = 0;
};

// The panel beside the page: lyrics or Up Next.
class SidePanel {
public:
  static constexpr float kWidth = 360;
  void Draw(Ui& ui, const Box& box);
  void Closed() { feed_.Forget(); } // it starts afresh when it is next opened

private:
  void Lyrics(Ui& ui, const Song& song, const Box& view);
  void Synced(Ui& ui, const std::vector<LyricLine>& lines, const Box& view);
  LyricsFeed feed_;
  Scrolled scroll_;
  float content_ = 0;
  bool following_ = true;
  int active_ = -1;
  QueueList queue_;
};

// The full-window player: a blurred backdrop from the cover, the cover and controls on the left, and large
// synced lyrics, or the queue, on the right.
class FullPlayer {
public:
  // The player's grid for a window size, in points: equal margins left and right, a fixed gutter between the
  // cover and the lyrics, and strips at the top and bottom that nothing scrolls under.
  struct Layout {
    static constexpr float kTop = 56, kBottom = 72, kGutter = 72, kMinMargin = 48, kMaxLyrics = 760;
    static constexpr float kBelowCover = 200; // title, progress and transport
    static constexpr float kLargeCover = 400; // from here up the title steps up to match
    float cover, lyrics, margin;
    Layout(float width, float height);
    bool IsLarge() const { return cover >= kLargeCover; }
    float TitleSize() const { return IsLarge() ? 22.0f : 17.0f; }
    float SubtitleSize() const { return IsLarge() ? 16.0f : 15.0f; }
    // Lyrics grow with their column, so a line holds about as many words in a small window as in a large one.
    float LyricsSize() const;
    float LineGap() const;
  };
  void Draw(Ui& ui, const Box& window);
  void Closed(); // it starts afresh when it is next opened

private:
  struct Line { Eased opacity, blur; };
  void DrawBackdrop(Ui& ui, const Song* song, const Box& window);
  void Controls(Ui& ui, const Song& song, const Layout& layout, const Box& band);
  void Scrubber(Ui& ui, Flow& flow);
  void Lyrics(Ui& ui, const Song& song, const Layout& layout, const Box& view);
  void Synced(Ui& ui, const std::vector<LyricLine>& lines, const Layout& layout, const Box& view);

  bool showQueue_ = false, scrubbing_ = false;
  float at_ = 0;
  int64_t song_ = 0;
  // What is behind now, and what was before it.
  struct Picture { std::string key; Backdrop cover, orbits; };
  std::array<Picture, 2> pictures_;
  int front_ = 0;
  Eased fade_{1}, bar_{7};

  LyricsFeed feed_;
  QueueList queue_;
  Scrolled scroll_;
  float content_ = 0;
  bool following_ = true, wasFocused_ = false;
  double resumeAt_ = -1;
  int active_ = -1;
  std::vector<Line> lines_;
};

// The account, recommendations, the accent colour, the music server and updates, over the window.
class SettingsPanel {
public:
  SettingsPanel();
  ~SettingsPanel();
  void Draw(Ui& ui, const Box& window);
  void Closed(Ui& ui); // saves what was typed

private:
  struct Server; // the music server's fields, and how the last test of them went
  void Account(Ui& ui, Flow& flow);
  void Recommendations(Ui& ui, Flow& flow);
  void Accents(Ui& ui, Flow& flow);
  void MusicServer(Ui& ui, Flow& flow);
  void Updates(Ui& ui, Flow& flow);
  std::shared_ptr<Server> server_;
  Scrolled scroll_;
  float content_ = 0;
  bool showHidden_ = false;
};

// "Autoplay", with a switch.
void AutoplayToggle(Ui& ui, const Box& box);

} // namespace som::ui
