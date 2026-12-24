#include <algorithm>
#include "../format.h"
#include "../gpu.h"
#include "screens.h"

namespace som::ui {

using namespace look;

void PlayerBar::Draw(Ui& ui, const Box& box) {
  Player& player = ui.app.player;
  const float round = box.h / 2;
  Shadow(box, round, S(14), S(5), Black(0.3f));
  gpu::Glass(Dl(), 1, box.Min(), box.Max(), round, S(24), 1.6f, Hex(0x1E1E22, 0.6f));
  Border(box, Ink(0.08f), round);

  const Song* song = player.Current();
  const float middle = box.Center().y;
  float x = box.x + S(22);
  const auto button = [&](const char* id, Icon icon, const IconLook& look) {
    const bool pressed = IconButton(id, {x + S(16), middle}, icon, look);
    x += S(32);
    return pressed;
  };

  // The transport.
  if (button("shuffle", Icon::Shuffle, {.size = 13, .on = player.Shuffle()})) player.ToggleShuffle();
  x += S(6);
  if (button("previous", Icon::Backward, {.size = 15, .opacity = 1, .enabled = song != nullptr})) player.Previous();
  x += S(6);
  const Box play{x, middle - S(17), S(34), S(34)};
  const Touch t = Press("play", play, song != nullptr);
  Symbol(player.ShowPlaying() ? Icon::Pause : Icon::Play, play.Center(), 22, Ink((song ? 1 : 0.3f) * Dim(t)));
  if (t) player.Toggle();
  x += S(34 + 6);
  if (button("next", Icon::Forward, {.size = 15, .opacity = 1, .enabled = song != nullptr})) player.Next();
  x += S(6);
  if (button("repeat", player.Repeat() == Player::RepeatMode::One ? Icon::RepeatOne : Icon::Repeat, {.size = 13, .on = player.Repeat() != Player::RepeatMode::Off})) player.CycleRepeat();
  const float left = x + S(20);

  // Panels and volume.
  const float extras = S(32 * 3 + 80 + 4 * 3), right = box.Right() - S(22) - extras;
  x = right;
  Shell& shell = ui.shell;
  if (button("lyrics", Icon::QuoteText, {.size = 15, .on = shell.panelOpen && shell.panel == Shell::Panel::Lyrics})) shell.Toggle(Shell::Panel::Lyrics);
  x += S(4);
  if (button("queue", Icon::ListBullet, {.size = 15, .on = shell.panelOpen && shell.panel == Shell::Panel::Queue})) shell.Toggle(Shell::Panel::Queue);
  x += S(4);
  const bool muted = player.Muted() || player.Volume() <= 0.001f;
  if (button("mute", muted ? Icon::SpeakerSlash : Icon::SpeakerWave, {.size = 14})) player.ToggleMute();
  x += S(4);
  float volume = player.Muted() ? 0 : player.Volume();
  if (Slider("volume", {x, middle - S(10), S(80), S(20)}, volume, {.track = 4, .knob = 12})) player.SetVolume(volume);

  const Box room{left, box.y, right - S(20) - left, box.h};
  if (song) return NowPlaying(ui, *song, room);
  const Style style = Aligned(font::Detail(), Align::Center);
  TextIn(room, Ink(ink::kFaint), "Not playing", style);
}

void PlayerBar::NowPlaying(Ui& ui, const Song& song, const Box& box) {
  Player& player = ui.app.player;
  if (song_ != song.id) {
    song_ = song.id;
    scrubbing_ = false;
  }
  if (RightClicked(box)) ui.menus.Open(SongMenu(ui, song));
  const Box cover{box.x, Snap(box.Center().y - S(20)), S(40), S(40)};
  const Touch picture = Press("cover", cover);
  const Group art;
  Artwork(song.artwork, song.albumId, cover, S(radius::kThumb));
  art.Fade(Dim(picture));

  const float x = cover.Right() + S(10), w = box.Right() - x;
  const Style title = Sys(12, Weight::Semibold), artist = Sys(12), time = Digits(Sys(10));
  const float line = type::LineHeight(title), slider = S(12), top = Snap(box.Center().y - (line + S(3) + slider) / 2);
  // The title and the artist share what there is, each taking what the other leaves.
  const float dot = Measure("·", artist).x, room = std::max(0.0f, w - dot - S(10) - (song.explicit_ ? S(5 + 12) : 0));
  float first = Measure(song.title, title).x, second = Measure(song.artist, artist).x;
  if (first + second > room) {
    if (first <= room / 2) second = room - first;
    else if (second <= room / 2) first = room - second;
    else first = second = room / 2;
    first = Measure(song.title, title, first + 1).x; // cut short, a title is a little narrower than its share
    second = Measure(song.artist, artist, std::min(second, room - first) + 1).x;
  }
  const float whole = first + second + dot + S(10) + (song.explicit_ ? S(5 + 12) : 0);
  float at = Snap(x + (w - whole) / 2);
  const Touch words = Press("title", {at, top, whole, line});
  const Group group;
  Text({at, top}, Ink(1), song.title, title, first + 1);
  at += first + S(5);
  Text({at, top}, Ink(ink::kMuted), "·", artist);
  at += dot + S(5);
  Text({at, top}, Ink(ink::kSecondary), song.artist, artist, second + 1);
  if (song.explicit_) Explicit({at + second + S(5), Snap(top + (line - S(12)) / 2)}, 12);
  group.Fade(Dim(words));
  if (picture || words) ui.shell.fullPlayerOpen = true;

  const float duration = std::max(1.0f, (float)player.Duration());
  const Box row{x, top + line + S(3), w, slider};
  const Box track{row.x + S(34 + 8), row.y, row.w - S(34 + 8) * 2, row.h};
  float share = scrubbing_ ? at_ : std::clamp((float)player.DisplayTime() / duration, 0.0f, 1.0f);
  bool released = false;
  if (Slider("position", track, share, {.track = 3, .knob = 9}, player.Loaded(), &released)) {
    scrubbing_ = true;
    at_ = share;
  } else if (released && scrubbing_) {
    player.Seek(at_ * duration);
    scrubbing_ = false;
  }
  TextIn({row.x, row.y, S(34), row.h}, Ink(ink::kMuted), format::Clock(share * duration), Aligned(time, Align::Right));
  TextIn({row.Right() - S(34), row.y, S(34), row.h}, Ink(ink::kMuted), format::Clock(duration), time);
  if (player.ShowPlaying()) WakeIn(0.25);
}

} // namespace som::ui
