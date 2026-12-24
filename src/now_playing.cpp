#include "now_playing.h"
#include <cmath>

namespace som {
namespace {
constexpr int kCoverSize = 600;
constexpr double kDrift = 1.5; // seconds Windows' clock may be off by before it is put right
constexpr double kRemind = 5;  // Windows asks to be told the time about this often while a song plays
}

NowPlaying::NowPlaying(Player& player, SystemControls& controls, Covers covers) : player_(player), controls_(controls), covers_(std::move(covers)) {
  controls_.onButton = [this](SystemControls::Button button) {
    if (!player_.Current()) return;
    switch (button) {
      case SystemControls::Button::Play: if (!player_.ShowPlaying()) player_.Toggle(); break;
      case SystemControls::Button::Pause: player_.Pause(); break;
      case SystemControls::Button::Next: player_.Next(); break;
      case SystemControls::Button::Previous: player_.Previous(); break;
    }
  };
  controls_.onSeek = [this](double seconds) { if (player_.Current()) player_.Seek(seconds); };
}

NowPlaying::~NowPlaying() {
  controls_.onButton = {};
  controls_.onSeek = {};
  if (shown_) controls_.Clear();
}

void NowPlaying::Update() {
  const Song* song = player_.Current();
  if (!song || !(player_.Loaded() || player_.Matching())) {
    if (shown_) controls_.Clear();
    shown_.reset();
    return;
  }
  const double now = async::Now();
  if (coverSong_ != song->id || !shown_) LoadCover(*song);
  const Shown next{song->id, player_.ShowPlaying(), cover_ != nullptr, player_.Duration(), player_.DisplayTime(), now};
  const bool newSong = !shown_ || shown_->song != next.song;
  const bool newState = newSong || shown_->playing != next.playing;
  // Windows moves the clock on by itself.
  const bool newTime = newState || std::abs(shown_->duration - next.duration) >= 0.5 ||
                       std::abs(shown_->elapsed + (next.playing ? now - shown_->at : 0) - next.elapsed) >= kDrift || (next.playing && now - shown_->at >= kRemind);
  if (newSong || shown_->cover != next.cover) controls_.ShowTrack({song->title, song->artist, song->album, cover_});
  if (newState) controls_.ShowPlaying(next.playing);
  if (newTime) {
    controls_.ShowTime(next.duration, next.elapsed);
    shown_ = next;
  } else {
    shown_->cover = next.cover;
  }
}

void NowPlaying::LoadCover(const Song& song) {
  if (coverSong_ == song.id && cover_) return;
  coverSong_ = song.id;
  cover_.reset();
  if (song.artwork.empty()) return;
  async::Spawn([self = std::weak_ptr<NowPlaying*>(self_), covers = covers_, id = song.id, artwork = song.artwork]() -> Task<void> {
    auto bytes = co_await covers(artwork, kCoverSize);
    const auto now = self.lock();
    if (!now || !bytes || bytes->empty() || (*now)->coverSong_ != id) co_return;
    (*now)->cover_ = std::make_shared<const std::string>(std::move(*bytes));
    (*now)->Update();
  });
}

} // namespace som
