#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include "async.h"
#include "player.h"

namespace som {

// Where Windows shows what is playing: beside its volume, on the lock screen, and wherever else the media keys
// and headphones' buttons come from. MakeSystemControls gives Windows' own; the tests have their own.
class SystemControls {
public:
  enum class Button { Play, Pause, Next, Previous };
  struct Track {
    std::string title, artist, album;
    std::shared_ptr<const std::string> cover; // a picture file, or nothing
  };
  virtual ~SystemControls() = default;
  virtual void ShowTrack(const Track& track) = 0; // and take buttons from here on
  virtual void ShowPlaying(bool playing) = 0;
  virtual void ShowTime(double duration, double elapsed) = 0;
  virtual void Clear() = 0; // nothing to show, and no buttons

  // Both are called on the UI thread.
  std::function<void(Button)> onButton;
  std::function<void(double)> onSeek;
};

// For a window of this process; none when Windows has no media controls (a server, or an N edition).
std::unique_ptr<SystemControls> MakeSystemControls(void* window);

// Keeps those controls telling what `player` does, and has them drive it.
class NowPlaying {
public:
  // Fetches a cover: a song's artwork, and how many pixels wide.
  using Covers = std::function<Task<std::optional<std::string>>(std::string artwork, int size)>;
  NowPlaying(Player& player, SystemControls& controls, Covers covers);
  ~NowPlaying();
  NowPlaying(const NowPlaying&) = delete;

  // Called whenever something may have changed. Windows is told only what did.
  void Update();
  // Whether it shows a song, and so gets the media keys.
  bool Showing() const { return shown_.has_value(); }

private:
  // What Windows was last told.
  struct Shown {
    int64_t song = 0;
    bool playing = false, cover = false;
    double duration = 0, elapsed = 0, at = 0;
  };
  void LoadCover(const Song& song);

  Player& player_;
  SystemControls& controls_;
  Covers covers_;
  std::optional<Shown> shown_;
  int64_t coverSong_ = 0; // whose cover was asked for last
  std::shared_ptr<const std::string> cover_;
  std::shared_ptr<NowPlaying*> self_ = std::make_shared<NowPlaying*>(this);
};

} // namespace som
