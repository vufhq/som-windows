#include <algorithm>
#include <cmath>
#include "../artwork.h"
#include "../format.h"
#include "../gpu.h"
#include "screens.h"

namespace som::ui {

using namespace look;

FullPlayer::Layout::Layout(float width, float height) {
  const float band = height - kTop - kBottom;
  cover = std::max(160.0f, std::min({height * 0.56f, band - kBelowCover, width * 0.36f}));
  const float least = std::max(kMinMargin, width * 0.07f);
  lyrics = std::clamp(width - 2 * least - cover - kGutter, 0.0f, kMaxLyrics);
  // Whatever the lyrics don't take is shared equally between the two sides.
  margin = std::max(0.0f, (width - cover - kGutter - lyrics) / 2);
}
float FullPlayer::Layout::LyricsSize() const { return std::clamp(std::round(lyrics * 0.055f), 26.0f, 40.0f); }
float FullPlayer::Layout::LineGap() const { return std::round(LyricsSize() * 0.88f); }

void FullPlayer::Closed() {
  feed_.Forget();
  scrubbing_ = false;
  song_ = 0;
  pictures_ = {};
  fade_.Jump(1);
}

void FullPlayer::Draw(Ui& ui, const Box& window) {
  Player& player = ui.app.player;
  const Song* current = player.Current();
  const std::optional<Song> song = current ? std::optional(*current) : std::nullopt;
  Fill(window, kBg);
  DrawBackdrop(ui, song ? &*song : nullptr, window);

  if (song) {
    if (song_ != song->id) {
      song_ = song->id;
      scrubbing_ = false;
    }
    const Layout layout(window.w / Scale(), window.h / Scale());
    const Box band{window.x + S(layout.margin), window.y + S(Layout::kTop), window.w - S(layout.margin) * 2, window.h - S(Layout::kTop + Layout::kBottom)};
    Controls(ui, *song, layout, band);
    const Box side{band.x + S(layout.cover + Layout::kGutter), band.y, S(layout.lyrics), band.h};
    if (ui.shell.fullPlayerQueue) {
      feed_.Forget();
      queue_.Draw(ui, side);
    } else Lyrics(ui, *song, layout, side);
  } else TextIn(window, Ink(ink::kMuted), "Nothing playing", Aligned(font::Body(), Align::Center));

  int pane = 3;
  const auto capsule = [&](const Box& box) {
    gpu::Glass(Dl(), pane++, box.Min(), box.Max(), box.h / 2, S(20), 1.6f, Hex(0x34343A, 0.45f));
    Border(box, Ink(0.06f), box.h / 2);
  };

  const Box close{window.x + S(16), window.y + S(8), S(56), S(34)};
  const Touch closing = Press("close", close);
  Hint("Close full player");
  capsule(close);
  Symbol(Icon::Xmark, close.Center(), 14, Ink(Dim(closing)), Weight::Semibold);
  if (closing) ui.shell.fullPlayerOpen = false;

  // Clear of the window's own buttons.
  const Box volume{window.Right() - S(46 * 3 + 16 + 16 + 22 + 10 + 110 + 16), window.y + S(8), S(16 + 22 + 10 + 110 + 16), S(34)};
  capsule(volume);
  const bool muted = player.Muted() || player.Volume() <= 0.001f;
  const Box speaker{volume.x + S(16), volume.y + S(6), S(22), S(22)};
  const Touch mute = Press("mute", speaker);
  Hint(player.Muted() ? "Unmute" : "Mute");
  Symbol(muted ? Icon::SpeakerSlash : Icon::SpeakerWave, speaker.Center(), 13, Ink(ink::kStrong * Dim(mute)));
  if (mute) player.ToggleMute();
  float level = player.Muted() ? 0 : player.Volume();
  if (Slider("volume", {speaker.Right() + S(10), volume.y, S(110), volume.h}, level, {.track = 4, .knob = 12})) player.SetVolume(level);

  const Box choice{window.Right() - S(16 + 92), window.Bottom() - S(16 + 38), S(92), S(38)};
  capsule(choice);
  for (int i = 0; i < 2; ++i) {
    const Box part{choice.x + S(4) + S(44) * (float)i, choice.y + S(4), S(40), S(30)};
    const bool on = ui.shell.fullPlayerQueue == (i == 1);
    const Touch t = Press(i ? "up next" : "lyrics", part);
    Hint(i ? "Up next" : "Lyrics");
    if (on) Fill(part, Accent(Dim(t)), part.h / 2);
    Symbol(i ? Icon::ListBullet : Icon::QuoteBubble, part.Center(), 14, Faded(on ? OnAccent() : Ink(ink::kStrong), Dim(t)), Weight::Medium);
    if (t) ui.shell.fullPlayerQueue = i == 1;
  }
  if (player.ShowPlaying()) WakeIn(0.25);
}

void FullPlayer::DrawBackdrop(Ui&, const Song* song, const Box& window) {
  const std::string key = song ? song->artwork + '\n' + std::to_string(song->albumId) : "";
  if (pictures_[(size_t)front_].key != key) {
    const bool first = pictures_[0].key.empty() && pictures_[1].key.empty();
    front_ ^= 1;
    pictures_[(size_t)front_].key = key;
    fade_.Jump(first ? 1.0f : 0.0f);
  }
  const float shown = fade_.To(1, Curve::EaseInOut, 0.6f);
  const auto picture = [&](Picture& p, float opacity) {
    if (p.key.empty()) return;
    const size_t split = p.key.rfind('\n');
    const std::string artwork = p.key.substr(0, split);
    // som's own cover fills in until the real one is there, or when there is none.
    if (const std::vector<uint8_t>* little = artwork::Little(artwork)) p.cover.Draw(Dl(), window.Min(), window.Max(), Scale(), artwork, *little, opacity, 1.6f);
    else {
      const int64_t seed = std::strtoll(p.key.c_str() + split + 1, nullptr, 10);
      const int index = (int)((seed < 0 ? 0 - (uint64_t)seed : (uint64_t)seed) % 4);
      p.orbits.Draw(Dl(), window.Min(), window.Max(), Scale(), "orbits " + std::to_string(index), LittleOrbital(index), opacity, 1.3f);
    }
  };
  if (shown < 1) picture(pictures_[(size_t)(front_ ^ 1)], 1);
  picture(pictures_[(size_t)front_], shown);
  Fill(window, full_player::kScrim);
}

void FullPlayer::Controls(Ui& ui, const Song& song, const Layout& layout, const Box& band) {
  Player& player = ui.app.player;
  const float side = Snap(S(layout.cover));
  const Style title = Sys(layout.TitleSize(), Weight::Semibold), under = Sys(layout.SubtitleSize());
  const float words = type::LineHeight(title) + S(2) + type::LineHeight(under), time = type::LineHeight(font::Caption());
  const float height = side + S(22) + std::max(S(30), words) + S(20 + 16 + 6) + time + S(22 + 44);
  Flow flow{Snap(band.x), Snap(band.Center().y - height / 2), side};

  const Box cover = flow.Take(side);
  Shadow(cover, S(radius::kCover), S(30), S(16), Black(0.5f));
  Artwork(song.artwork, song.albumId, cover, S(radius::kCover));
  flow.Gap(22);

  const Box about = flow.Take(std::max(S(30), words));
  const float room = about.w - S(10 + 8 + 10 + 30 + 10 + 30);
  const float named = Text(about.Min(), Ink(1), song.title, title, room - (song.explicit_ ? S(20) : 0)).x;
  if (song.explicit_) Explicit({about.x + named + S(6), Snap(about.y + (type::LineHeight(title) - S(14)) / 2)}, 14);
  Text({about.x, about.y + type::LineHeight(title) + S(2)}, Ink(ink::kSecondary), format::ArtistAndAlbum(song.artist, song.album, song.title), under, room);
  const auto circle = [&](const char* id, float x, Icon icon, ImU32 tint) {
    const Box box{x, about.y, S(30), S(30)};
    const Touch t = Press(id, box);
    Fill(box, Faded(full_player::kButtonFill, Dim(t)), box.w / 2);
    Symbol(icon, box.Center(), 13, Faded(tint, Dim(t)), Weight::Bold);
    if (t && icon == Icon::Ellipsis) ui.menus.Open(SongMenu(ui, song), box);
    return t.clicked;
  };
  const bool liked = ui.app.IsLiked(song);
  if (circle("like", about.Right() - S(70), liked ? Icon::HeartFill : Icon::Heart, liked ? Accent() : Ink(1))) ui.app.ToggleLike(song);
  Hint(liked ? "Unlike song" : "Like song");
  circle("more", about.Right() - S(30), Icon::Ellipsis, Ink(1));
  Hint("More");

  flow.Gap(20);
  Scrubber(ui, flow);
  flow.Gap(22);

  const Box row = flow.Take(S(44));
  int at = 0;
  const auto glyph = [&](const char* id, Icon icon, float size, bool dim) {
    const Box box{row.x + (row.w - S(44)) / 4 * (float)at++, row.y, S(44), S(44)};
    const Touch t = Press(id, box);
    Hint(id);
    Symbol(icon, box.Center(), size, Ink((dim ? ink::kSecondary : 1) * Dim(t)));
    return t.clicked;
  };
  if (glyph("Shuffle", Icon::Shuffle, 18, !player.Shuffle())) player.ToggleShuffle();
  if (glyph("Previous song", Icon::Backward, 30, false)) player.Previous();
  if (glyph(player.ShowPlaying() ? "Pause" : "Play", player.ShowPlaying() ? Icon::Pause : Icon::Play, 40, false)) player.Toggle();
  if (glyph("Next song", Icon::Forward, 30, false)) player.Next();
  if (glyph("Repeat", player.Repeat() == Player::RepeatMode::One ? Icon::RepeatOne : Icon::Repeat, 18, player.Repeat() == Player::RepeatMode::Off)) player.CycleRepeat();
}

void FullPlayer::Scrubber(Ui& ui, Flow& flow) {
  Player& player = ui.app.player;
  const float duration = std::max(1.0f, (float)player.Duration());
  const Box box = flow.Take(S(16));
  const Touch t = Press("position", box);
  const float under = std::clamp((ImGui::GetIO().MousePos.x - box.x) / box.w, 0.0f, 1.0f);
  if (t.held && player.Loaded()) {
    scrubbing_ = true;
    at_ = under * duration;
  } else if (!t.held && scrubbing_) {
    player.Seek(at_);
    scrubbing_ = false;
  }
  const float time = std::clamp(scrubbing_ ? at_ : (float)player.DisplayTime(), 0.0f, duration);
  const float high = S(bar_.To(t.hovered || scrubbing_ ? 10.0f : 7.0f, Curve::EaseOut, 0.12f));
  const Box line{box.x, box.Center().y - high / 2, box.w, high};
  Fill(line, Ink(ink::kGhost), high / 2);
  const float done = line.w * time / duration;
  Fill({line.x, line.y, done, line.h}, Ink(ink::kStrong), std::min(done, high) / 2);
  flow.Gap(6);
  const Style style = Digits(font::Caption());
  const Box times = flow.Take(type::LineHeight(style));
  Text(times.Min(), Ink(ink::kSecondary), format::Clock(time), style);
  Text(times.Min(), Ink(ink::kSecondary), "−" + format::Clock(duration - time), Aligned(style, Align::Right), times.w);
}

void FullPlayer::Lyrics(Ui& ui, const Song& song, const Layout& layout, const Box& view) {
  if (feed_.Follow(ui, song)) {
    following_ = true;
    wasFocused_ = false;
    resumeAt_ = -1;
    active_ = -1;
    scroll_ = {};
    lines_.clear();
  }
  const som::Lyrics::Page& page = ui.app.lyrics.For(song.id);
  if (page.state == Load::Idle || page.state == Load::Loading) Spinner(view.Center(), 32);
  else if (page.state == Load::Failed) {
    Flow flow{view.x + S(60), Snap(view.Center().y - S(45)), std::max(S(120), view.w - S(120))};
    if (ErrorBlock(flow, "Lyrics couldn't be loaded.")) LyricsFeed::Retry(ui, song);
  } else if (!page.instrumental && !page.lines.empty()) Synced(ui, page.lines, layout, view);
  else if (!page.instrumental && !page.text.empty()) {
    const Clip clip(view);
    Style style = Sys(layout.LyricsSize() * 0.7f, Weight::Bold, 0);
    style.lineSpacing = S(10);
    Flow flow{view.x, view.y - ScrollDown(scroll_, view, content_), view.w};
    const float from = flow.y;
    flow.Gap(90);
    Paragraph(flow, Ink(1), page.text, style);
    flow.Gap(90);
    content_ = flow.y - from;
    ScrollBar(scroll_, "bar", view, content_);
  } else TextIn(view, Ink(ink::kMuted), page.instrumental ? "Instrumental" : "No lyrics", Aligned(font::Heading(), Align::Center));
}

void FullPlayer::Synced(Ui& ui, const std::vector<LyricLine>& lines, const Layout& layout, const Box& view) {
  Player& player = ui.app.player;
  const Style style = Sys(layout.LyricsSize(), Weight::Bold, 0);
  const float gap = S(layout.LineGap());
  const auto words = [](const LyricLine& line) { return line.text.empty() ? std::string_view("♪") : std::string_view(line.text); };
  std::vector<float> tops(lines.size() + 1);
  tops[0] = S(240);
  for (size_t i = 0; i < lines.size(); ++i) tops[i + 1] = tops[i] + Measure(words(lines[i]), style, view.w).y + gap;
  content_ = tops.back() - gap + S(240);
  scroll_.limit = std::max(0.0f, content_ - view.h);
  const auto center = [&](int i) { scroll_.Ease((tops[(size_t)i] + tops[(size_t)i + 1] - gap) / 2 - view.h / 2, Curve::Smooth, 0.5f); };

  const Clip clip(view);
  // Scrolling stops the lyrics following the song, until five seconds after it ends.
  constexpr double kResumeDelay = 5, kSettle = 0.15;
  const double wheeled = scroll_.wheeledAt;
  ScrollDown(scroll_, view, content_);
  if (scroll_.wheeledAt != wheeled) {
    following_ = false;
    resumeAt_ = scroll_.wheeledAt + kSettle + kResumeDelay;
  }
  if (resumeAt_ >= 0) {
    if (Now() >= resumeAt_) {
      resumeAt_ = -1;
      following_ = true;
    } else WakeIn(resumeAt_ - Now());
  }

  const int active = lyrics::ActiveIndex(lines, player.DisplayTime());
  if (active != active_) {
    active_ = active;
    if (following_ && active >= 0) center(active);
  }
  // Something to follow: the song is playing, a line is current, and the listener isn't reading elsewhere.
  const bool focused = following_ && active >= 0 && player.ShowPlaying();
  if (focused && !wasFocused_) center(active);
  wasFocused_ = focused;

  if (lines_.size() != lines.size()) lines_.assign(lines.size(), {});
  const float y = view.y - Snap(scroll_.at);
  const Group group;
  for (size_t i = 0; i < lines.size(); ++i) {
    const LyricEmphasis emphasis = lyrics::Emphasis((int)i, active, focused, ink::kSecondary);
    const float opacity = lines_[i].opacity.To((float)emphasis.opacity, Curve::Smooth, 0.45f), blur = lines_[i].blur.To((float)emphasis.blur, Curve::Smooth, 0.45f);
    const Box box{view.x, y + tops[i], view.w, tops[i + 1] - tops[i] - gap};
    if (!Seen(box.Inset(0, -S(12)))) continue;
    const Id scope((int64_t)i);
    const Touch t = Press("line", box);
    // To half a pixel, so few pictures of each line are needed.
    type::Draw(Dl(), box.Min(), Ink(opacity * Dim(t)), words(lines[i]), style, box.w, Still() ? 0 : std::round(S(blur) * 2) / 2);
    if (t) {
      if (player.Loaded()) player.Seek(lines[i].time);
      following_ = true;
      resumeAt_ = -1;
    }
  }
  group.FadeEnds(view, view.h * 0.12f);
}

} // namespace som::ui
