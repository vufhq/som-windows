#include <algorithm>
#include <cmath>
#include "../format.h"
#include "imgui_internal.h"
#include "screens.h"

namespace som::ui {

using namespace look;

// --- Lyrics -----------------------------------------------------------------------------------------

bool LyricsFeed::Follow(Ui& ui, const Song& song) {
  if (song.id == song_) return false;
  loading_.Cancel();
  loading_ = CancelToken::Make();
  song_ = song.id;
  async::Spawn([&lyrics = ui.app.lyrics, song, cancel = loading_] { return lyrics.LoadFor(song, false, cancel); });
  return true;
}
void LyricsFeed::Retry(Ui& ui, const Song& song) {
  async::Spawn([&lyrics = ui.app.lyrics, song] { return lyrics.LoadFor(song, true); });
}

void SidePanel::Draw(Ui& ui, const Box& box) {
  const float round = S(radius::kPanel);
  Shadow(box, round, S(18), S(6), Black(0.35f));
  Fill(box, kSurface, round);
  Shell& shell = ui.shell;
  shell.panel = Segments("panel", {box.x + S(14), box.y + S(14), box.w - S(28), S(26)}, {Shell::Title(Shell::Panel::Lyrics), Shell::Title(Shell::Panel::Queue)}, (int)shell.panel) == 0 ? Shell::Panel::Lyrics : Shell::Panel::Queue;
  const Box view{box.x, box.y + S(54), box.w, box.h - S(54) - S(2)};
  if (shell.panel == Shell::Panel::Queue) {
    feed_.Forget();
    queue_.Draw(ui, view);
  } else if (const Song* song = ui.app.player.Current()) Lyrics(ui, *song, view);
  else {
    Flow flow{view.x + S(16), view.y, view.w - S(32)};
    EmptyState(flow, Icon::QuoteText, "No song playing", "Lyrics show up here while music plays.");
  }
  Border(box, Ink(0.08f), round);
}

void SidePanel::Lyrics(Ui& ui, const Song& song, const Box& view) {
  if (feed_.Follow(ui, song)) {
    following_ = true;
    active_ = -1;
    scroll_ = {};
  }
  const som::Lyrics::Page& page = ui.app.lyrics.For(song.id);
  const auto middle = [&](float height) { return Flow{view.x + S(20), Snap(view.y + std::max(0.0f, (view.h - height) / 2)), view.w - S(40)}; };
  if (page.state == Load::Idle || page.state == Load::Loading) {
    const Style style = Aligned(Sys(13), Align::Center);
    Flow flow = middle(S(32 + 8 + 16));
    Spinner(flow.Take(S(32)).Center(), 32);
    flow.Gap(8);
    Paragraph(flow, Ink(ink::kSecondary), "Loading lyrics…", style);
  } else if (page.state == Load::Failed) {
    Flow flow = middle(S(90));
    if (ErrorBlock(flow, "Lyrics couldn't be loaded.")) LyricsFeed::Retry(ui, song);
  } else if (page.instrumental || (page.lines.empty() && page.text.empty())) {
    Flow flow = middle(S(240));
    if (page.instrumental) EmptyState(flow, Icon::Note, "Instrumental", "This song has no lyrics.");
    else EmptyState(flow, Icon::QuoteText, "No lyrics found", "Lyrics aren't available for this song yet.");
  } else if (!page.lines.empty()) Synced(ui, page.lines, view);
  else {
    const Style note = Sys(10);
    Text({view.x + S(20), view.y}, Ink(0.55f), "Timed lyrics unavailable", note);
    if (TextLink("lrclib", {view.x + S(20), view.Bottom() - S(20)}, "Lyrics by LRCLIB", note, Accent())) ui.Browse("https://lrclib.net");
    const Box room{view.x, view.y + S(20), view.w, view.h - S(20 + 28)};
    const Clip clip(room);
    Style words = Sys(15, Weight::Regular, 0);
    words.lineSpacing = S(12);
    Flow flow{view.x + S(20), room.y + S(20) - ScrollDown(scroll_, room, content_), view.w - S(40)};
    const float from = flow.y;
    Paragraph(flow, Ink(1), page.text, words);
    content_ = flow.y - from + S(40);
    ScrollBar(scroll_, "bar", room, content_);
  }
}

void SidePanel::Synced(Ui& ui, const std::vector<LyricLine>& lines, const Box& view) {
  Player& player = ui.app.player;
  const Style note = Sys(10);
  const Box head{view.x + S(20), view.y, view.w - S(40), S(44)};
  TextIn(head, Ink(0.55f), "Lyrics · LRCLIB", note);
  const ButtonLook small_{.height = 20, .size = 10};
  const char* label = following_ ? "Following" : "Follow lyrics";
  bool jump = false;
  if (Button("follow", {head.Right() - ButtonWidth(label, small_), Snap(head.Center().y - S(10))}, label, small_)) jump = following_ = !following_;

  const Box room{view.x, head.Bottom() + S(8), view.w, view.h - S(52)};
  const Style style = Sys(17, Weight::Semibold, 0);
  const float width = view.w - S(40);
  const int active = lyrics::ActiveIndex(lines, player.DisplayTime());
  const auto words = [](const LyricLine& line) { return line.text.empty() ? std::string_view("♪") : std::string_view(line.text); };
  std::vector<float> tops(lines.size() + 1);
  tops[0] = S(140); // so the first and last lines can reach the middle
  for (size_t i = 0; i < lines.size(); ++i) tops[i + 1] = tops[i] + std::max(S(44), Measure(words(lines[i]), style, width).y) + S(24);
  content_ = tops.back() - S(24) + S(140);
  scroll_.limit = std::max(0.0f, content_ - room.h);
  const auto center = [&](int i) { return (tops[(size_t)i] + tops[(size_t)i + 1] - S(24)) / 2 - room.h / 2; };
  if (active != active_) {
    active_ = active;
    if (following_ && active >= 0) scroll_.Ease(center(active), Curve::EaseInOut, 0.25f);
  }
  if (jump && active >= 0) scroll_.Jump(center(active));
  // Dragging across the words stops them following.
  if (ImGui::IsMouseDragging(0, S(10)) && room.Contains(ImGui::GetIO().MouseClickedPos[0]) && Over(room)) following_ = false;

  const Clip clip(room);
  const float y = room.y - ScrollDown(scroll_, room, content_);
  const bool loaded = player.Loaded();
  for (size_t i = 0; i < lines.size(); ++i) {
    const Box box{view.x + S(20), y + tops[i], width, tops[i + 1] - tops[i] - S(24)};
    if (!Seen(box)) continue;
    const Id scope((int64_t)i);
    const Touch t = Press("line", box, loaded);
    TextIn(box, Ink(((int)i == active ? 1 : 0.45f) * Dim(t) * (loaded ? 1 : 0.5f)), words(lines[i]), style);
    if (t) {
      player.Seek(lines[i].time);
      following_ = true;
    }
  }
  ScrollBar(scroll_, "bar", room, content_);
  if (player.ShowPlaying()) WakeIn(0.25);
}

// --- Up Next ----------------------------------------------------------------------------------------

namespace {

constexpr float kQueueRow = 48;

// One song in the list. `press` is false for the picture of one being dragged.
Touch QueueRow(Ui& ui, const Box& box, const Song& song, bool current, bool autoplay) {
  const Touch t = Press("row", box);
  if (Over(box)) Fill(box.Inset(-S(6), 0), Ink(ink::kHover), S(radius::kArt));
  const Group group;
  Artwork(song.artwork, song.albumId, {box.x, box.y + S(6), S(36), S(36)}, S(radius::kThumb));
  const Player& player = ui.app.player;
  float right = box.Right();
  if (current && player.ShowPlaying()) {
    const Bars bars{4, 1.5f, 1.5f, 12};
    right -= WidthOf(bars);
    Waveform({right, box.Center().y}, bars, true, Ink(0.85f));
  } else {
    const std::string clock = format::Clock(song.Duration());
    const Style digits = Digits(font::Detail());
    right -= Measure(clock, digits).x;
    TextIn({right, box.y, box.Right() - right + 1, box.h}, Ink(ink::kMuted), clock, digits);
  }
  const Style title = current ? font::Medium() : font::Body(), under = font::Detail();
  const float x = box.x + S(46), room = right - S(18) - x;
  float y = Snap(box.Center().y - (type::LineHeight(title) + S(2) + type::LineHeight(under)) / 2);
  Text({x, y}, Ink(current ? 1 : 0.93f), song.title, title, room);
  y += type::LineHeight(title) + S(2);
  float tag = 0;
  if (autoplay) {
    const float width = SymbolWidth(Icon::Infinity, 10);
    Symbol(Icon::Infinity, {x + width / 2, y + type::LineHeight(under) / 2}, 10, Ink(ink::kMuted), Weight::Bold);
    tag = width + S(5);
  }
  Text({x + tag, y}, Ink(ink::kSecondary), song.artist, under, room - tag);
  group.Fade(Dim(t));
  return t;
}

void ListHeading(Flow& flow, const std::string& text) {
  flow.Gap(8);
  flow.y += Text({flow.x, flow.y}, Ink(0.55f), text, Sys(11, Weight::Semibold), flow.w).y;
  flow.Gap(4);
}

const char* ModeOf(const Player& player) {
  if (player.Repeat() == Player::RepeatMode::One) return "Repeating this song";
  if (player.Shuffle()) return "Shuffled";
  if (player.Repeat() == Player::RepeatMode::All) return "Repeating the queue";
  return "Playing in order";
}

} // namespace

void QueueList::Draw(Ui& ui, const Box& view) {
  Player& player = ui.app.player;
  const std::vector<Player::QueueItem> upcoming = player.Queue();
  const Clip clip(view);
  Flow flow{view.x + S(16), view.y - ScrollDown(scroll_, view, content_), view.w - S(32)};
  const float from = flow.y;
  if (const Song* current = player.Current()) {
    ListHeading(flow, "Now playing");
    const Id scope("current");
    const Song song = *current;
    if (QueueRow(ui, flow.Take(S(kQueueRow)), song, true, player.CurrentOrigin() == Player::Origin::Autoplay)) player.Toggle();
    flow.Gap(6);
  }
  ListHeading(flow, std::string("Next · ") + ModeOf(player));
  std::function<void()> act;
  if (upcoming.empty()) {
    flow.Gap(6);
    Paragraph(flow, Ink(ink::kFaint), ui.app.autoplay.Enabled() ? "Nothing queued. Autoplay adds similar songs as this one ends." : "Nothing queued. Play a list, or right-click a song.", font::Detail());
    flow.Gap(6);
  } else {
    rows_.Draw(flow, upcoming.size(), 0, S(kQueueRow), [](size_t) { return S(kQueueRow); }, [&](size_t i, const Box& box) {
      const Player::QueueItem& item = upcoming[i];
      const Id scope((int64_t)item.id);
      const Group group;
      const Touch t = QueueRow(ui, box, item.song, false, item.origin == Player::Origin::Autoplay);
      if (reorder_.Row(i, box, t)) group.Fade(0.3f);
      if (t) act = [&player, id = item.id] { player.PlayQueued(id); };
      if (RightClicked(box)) {
        MenuItem now, next, remove;
        now.title = "Play now";
        now.icon = Icon::Play;
        now.act = [&player, id = item.id] { player.PlayQueued(id); };
        next.title = "Move to next";
        next.icon = Icon::ArrowToTop;
        next.act = [&player, id = item.id, first = upcoming[0].id] { player.MoveQueued(id, first); };
        remove.title = "Remove from queue";
        remove.icon = Icon::Trash;
        remove.destructive = true;
        remove.act = [&player, id = item.id] { player.RemoveQueued(id); };
        ui.menus.Open({now, next, remove});
      }
    });
    std::vector<Song> songs;
    if (reorder_.Dragging()) for (const Player::QueueItem& item : upcoming) songs.push_back(item.song);
    if (const auto move = reorder_.End({flow.x, view.y, flow.w, view.h}, scroll_, upcoming.size(), songs))
      // By identity, so repeated copies of one song stay distinct.
      player.MoveQueued(upcoming[(size_t)move->from].id, (size_t)move->to < upcoming.size() ? upcoming[(size_t)move->to].id : 0);
  }
  if (ui.app.autoplay.Fetching()) {
    const Box line = flow.Take(S(28));
    Spinner({line.x + S(8), line.Center().y}, 14);
    TextIn({line.x + S(24), line.y, line.w - S(24), line.h}, Ink(ink::kMuted), "Finding similar songs…", font::Detail());
  }
  flow.Gap(10);
  Hairline(flow.x, flow.y, flow.w);
  flow.Gap(10);
  AutoplayToggle(ui, flow.Take(S(44)));
  flow.Gap(16);
  content_ = flow.y - from;
  ScrollBar(scroll_, "bar", view, content_);
  if (act) act();
}

void AutoplayToggle(Ui& ui, const Box& box) {
  bool on = ui.app.autoplay.Enabled();
  if (Switch("autoplay", {box.Right() - S(38), Snap(box.Center().y - S(11))}, on)) ui.app.SetAutoplay(on);
  Symbol(Icon::Infinity, {box.x + S(12), box.Center().y}, 15, Accent());
  const Style title = font::Medium(), under = font::Detail(2);
  const float x = box.x + S(32), room = box.w - S(32 + 38 + 12);
  const float height = type::LineHeight(title) + S(2) + Measure("Keep playing similar songs when your music ends", under, room).y;
  const float y = Snap(box.Center().y - height / 2);
  Text({x, y}, Ink(1), "Autoplay", title);
  Text({x, y + type::LineHeight(title) + S(2)}, Ink(ink::kSecondary), "Keep playing similar songs when your music ends", under, room);
}

} // namespace som::ui
