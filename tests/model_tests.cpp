#define SOM_LEGACY_TEST_HOSTS
#define IMGUI_DEFINE_MATH_OPERATORS // before the first imgui.h, for ui.cpp below
#include <windows.h>
#include <algorithm>
#include <functional>
#include <iostream>
#include <stdexcept>
#include "net.h"

// Match requests are answered by hand; nothing here reaches the network or an embedded browser.
namespace som::net {
struct Captured { std::string url; Callback done; };
std::vector<Captured> matchRequests;
void GetMatch(std::string url, Callback done) { matchRequests.push_back({std::move(url), std::move(done)}); }
}
#include "player.h"
#include "webview.h"
#include "../src/player.cpp"

// Submit the actual queue drawer with synthetic ImGui input, without a D3D window.
#include "../src/ui.cpp"

namespace som::artwork {
void Init(ID3D11Device*) {}
void BeginFrame() {}
void Shutdown() {}
ImTextureID Get(const std::string&, float, float* fade) { if (fade) *fade = 1; return 0; }
bool Animating() { return false; }
}
static std::vector<std::string> playerCommands;
void som::PlayerHost::Send(const std::string& json) { playerCommands.push_back(json); }

static void Check(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

static som::Song Song(int64_t id, int64_t album = 10) {
  som::Song s;
  s.id = id;
  s.title = "Song " + std::to_string(id);
  s.artist = "Artist";
  s.albumId = album;
  s.album = "Album " + std::to_string(album);
  s.artwork = "https://example.com/artwork.jpg";
  return s;
}

static void TestQueue() {
  som::Player p;
  p.MoveQueued(99, 0);
  p.RemoveQueued(99);
  p.PlayList({Song(1), Song(2), Song(2), Song(3), Song(4)}, 0);
  const auto initial = p.Queue();
  Check(initial.size() == 4 && initial[0].id != initial[1].id, "duplicate occurrences need unique IDs");
  p.MoveQueued(initial[3].id, initial[0].id);
  Check(p.Queue()[0].song.id == 4 && p.Current()->id == 1, "move last to first without changing current");
  p.MoveQueued(initial[3].id, 0);
  Check(p.Queue().back().song.id == 4, "move first to end");
  p.MoveQueued(initial[0].id, initial[2].id);
  Check(p.Queue()[0].id == initial[1].id && p.Queue()[1].id == initial[0].id, "move duplicate independently");
  p.RemoveQueued(initial[0].id);
  Check(p.Queue().size() == 3 && p.Queue()[0].id == initial[1].id, "remove only selected duplicate");
  p.ToggleShuffle();
  p.ToggleShuffle();
  Check(p.Queue().size() == 3 && p.Current()->id == 1 && p.Queue().back().song.id == 4,
        "unshuffle must not resurrect deleted entries or truncate the original list");
  p.CycleRepeat();
  p.PlayQueued(initial[3].id);
  p.Next();
  Check(p.Current()->id == 1 && p.Queue().size() == 3, "repeat excludes removed entries");
  const auto unchanged = p.Queue();
  p.MoveQueued(initial[0].id, 0);
  p.MoveQueued(unchanged[0].id, 999999);
  p.RemoveQueued(999999);
  Check(p.Queue()[0].id == unchanged[0].id, "ignore stale or invalid edit targets");
  p.PlayList({Song(8), Song(9)}, 0);
  p.MoveQueued(initial[1].id, 0);
  p.RemoveQueued(initial[1].id);
  Check(p.Queue().size() == 1 && p.Queue()[0].song.id == 9, "old playlist IDs must not edit new entries");
  p.RemoveQueued(p.Queue()[0].id);
  Check(p.Queue().empty() && p.Current()->id == 8, "remove last upcoming entry without stopping current");
  p.PlayNext(Song(10));
  p.AddToQueue(Song(11));
  Check(p.Queue().size() == 2 && p.Queue()[0].song.id == 10, "adding works after all upcoming entries are removed");
}

static bool Sent(const char* text) {
  return std::any_of(playerCommands.begin(), playerCommands.end(), [&](const std::string& c) { return c.find(text) != std::string::npos; });
}

static void TestPlayback() {
  using som::net::matchRequests;
  const auto reply = [](size_t request, const char* body) {
    som::net::Response r{200, body};
    const auto done = matchRequests.at(request).done; // answering may add requests
    done(r);
  };
  const std::string playing = "{\"ev\":\"state\",\"state\":\"playing\"}";
  som::PlayerHost host;
  som::Player p;
  p.Attach(&host, 0.8f);
  matchRequests.clear();
  playerCommands.clear();

  // Matched before the page is up: loaded once it reports ready.
  som::Song one = Song(1), two = Song(2), three = Song(3);
  one.durationMs = two.durationMs = three.durationMs = 180000;
  p.PlayList({one, two}, 0);
  reply(0, "{\"candidates\":[{\"videoId\":\"video1\"}]}");
  Check(!p.Loaded() && playerCommands.empty(), "nothing is sent to a page that isn't up yet");
  p.OnMessage("{\"ev\":\"ready\"}");
  Check(p.Loaded() && Sent("video1"), "the waiting song loads when the page is ready");
  p.OnMessage(playing);
  Check(matchRequests.size() == 2, "the next song is matched while this one plays");

  p.Seek(-20);
  Check(p.DisplayTime() == 0, "seeking stops at the start");
  p.Pause();
  p.Seek(9999);
  Check(p.DisplayTime() == 180, "seeking stops at the end");
  p.Seek(NAN);
  Check(p.DisplayTime() == 180, "a seek that isn't a number is ignored");

  // Skipping to a song still being matched silences the old one straight away.
  p.OnMessage(playing);
  playerCommands.clear();
  p.Next();
  Check(p.Current()->id == 2 && Sent("\"pause\"") && !Sent("\"load\"") && p.ShowPlaying(), "the last song stops while the next is matched");
  p.PlayList({three}, 0);
  reply(1, "{\"candidates\":[{\"videoId\":\"video2\"}]}");
  Check(!Sent("video2"), "a late match can't replace the song chosen since");

  // A song with no match can be tried again.
  reply(2, "{\"candidates\":[]}");
  Check(!p.ShowPlaying() && !p.Error().empty(), "a song YouTube doesn't have stops with a message");
  p.Toggle();
  Check(matchRequests.size() == 4, "pressing play looks a failed song up again");
  reply(3, "{\"candidates\":[{\"videoId\":\"video3\"}]}");
  Check(p.Loaded() && Sent("video3"), "the second lookup plays");

  const size_t before = matchRequests.size();
  p.PlayNext(Song(4));
  Check(matchRequests.size() == before + 1, "a song queued next is matched ahead of time");
  p.JumpAhead(-3);
  Check(p.Current()->id == 3, "a stale jump is ignored");

  // The page dies and comes back: play loads the song afresh.
  p.OnMessage("{\"ev\":\"reloading\"}");
  Check(!p.Loaded() && !p.ShowPlaying(), "a reloading page has nothing loaded");
  playerCommands.clear();
  p.OnMessage("{\"ev\":\"ready\"}");
  p.Toggle();
  Check(p.Loaded() && Sent("video3"), "the song loads again after the page restarts");
  matchRequests.clear();
}

static void TestQueueInteraction() {
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {900, 700};
  io.DeltaTime = 1.0f / 60.0f;
  auto* font = io.Fonts->AddFontDefault();
  unsigned char* pixels;
  int width, height;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  ImGui::GetStyle().WindowPadding = {0, 0};
  som::Fonts fonts{font, font, font, font, font, font, font, font, font, font, font};
  som::g.queueOpen = true;
  som::g.player.PlayList({Song(1), Song(2), Song(2), Song(3)}, 0);
  const auto initial = som::g.player.Queue();
  const auto frame = [&] {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({900, 700});
    ImGui::Begin("test", nullptr, ImGuiWindowFlags_NoDecoration);
    som::QueueDrawer(fonts, {0, 0}, {360, 700});
    ImGui::End();
    ImGui::Render();
  };
  frame();
  frame();
  const float firstY = 148 + 5 * font->FontSize;
  io.AddMousePosEvent(100, firstY + 27);
  frame();
  io.AddMouseButtonEvent(0, true);
  frame();
  io.AddMousePosEvent(100, firstY + 2 * 56 + 45);
  frame();
  frame();
  io.AddMouseButtonEvent(0, false);
  frame();
  frame();
  Check(som::g.player.Queue().back().id == initial[0].id && som::g.player.Current()->id == 1,
        "dragging a duplicate row to the bottom must reorder it without playing it");
  io.AddMousePosEvent(331, firstY + 27);
  frame();
  io.AddMouseButtonEvent(0, true);
  frame();
  io.AddMouseButtonEvent(0, false);
  frame();
  Check(som::g.player.Queue().size() == 2 && som::g.player.Queue().front().song.id == 3 &&
        som::g.player.Current()->id == 1, "remove button must remove only its row without starting playback");
  ImGui::DestroyContext();
}

static void TestFullQueueInteraction() {
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {900, 700};
  io.DeltaTime = 1.0f / 60.0f;
  auto* font = io.Fonts->AddFontDefault();
  unsigned char* pixels;
  int width, height;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  som::AppApplyStyle(1);
  som::Fonts fonts{font, font, font, font, font, font, font, font, font, font, font};
  som::g.fullQueueScroll = 0;
  som::g.player = som::Player{};
  som::g.player.PlayList({Song(1), Song(2), Song(2), Song(3)}, 0);
  const auto initial = som::g.player.Queue();
  const auto frame = [&] {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({900, 700});
    ImGui::Begin("full-queue-test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
    som::Shortcuts();
    som::FullQueue(ImGui::GetWindowDrawList(), fonts, {0, 0}, {360, 700});
    ImGui::End();
    ImGui::Render();
  };
  frame();
  frame();
  const float firstY = 150 + 3 * font->FontSize; // the first upcoming row
  io.AddMousePosEvent(100, firstY + 2 * 60 + 27);
  frame();
  io.AddMouseButtonEvent(0, true);
  frame();
  io.AddMousePosEvent(100, firstY + 8);
  frame();
  frame();
  io.AddMouseButtonEvent(0, false);
  frame();
  frame();
  const auto queue = som::g.player.Queue();
  Check(queue.size() == 3 && queue[0].id == initial[2].id && queue[1].id == initial[0].id && som::g.player.Current()->id == 1,
        "dragging in the full player's queue reorders it without playing");

  // Escape closes an open menu before it closes the player behind it.
  const auto tap = [&](ImGuiKey key) {
    io.AddKeyEvent(key, true);
    frame();
    io.AddKeyEvent(key, false);
    frame();
  };
  const auto menuOpen = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); };
  som::g.fullOpen = true;
  io.AddMouseButtonEvent(1, true);
  frame();
  io.AddMouseButtonEvent(1, false);
  frame();
  Check(menuOpen(), "right-clicking a queued song opens its menu");
  tap(ImGuiKey_Escape);
  Check(!menuOpen() && som::g.fullOpen, "Escape closes the menu and leaves the full player open");
  tap(ImGuiKey_Escape);
  Check(!som::g.fullOpen, "a second Escape closes the full player");
  ImGui::DestroyContext();
}

static void TestKaraokeScrolling() {
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {600, 600};
  io.DeltaTime = 1.0f / 60;
  auto* font = io.Fonts->AddFontDefault();
  unsigned char* pixels;
  int width, height;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  som::AppApplyStyle(1);
  som::Fonts fonts{font, font, font, font, font, font, font, font, font, font, font};
  som::LyricsPage lyrics;
  for (int i = 0; i < 20; ++i)
    lyrics.lines.push_back({i * 5.0, "A deliberately long lyric line that wraps across the narrow panel"});
  som::g.player = som::Player{};
  som::g.player.Restore(Song(92001));
  som::g.lyricsFollow = true;
  som::g.lyricsLastTime = -100;
  const auto frame = [&](double seconds, bool motion) {
    som::g.player.OnMessage("{\"ev\":\"time\",\"t\":" + std::to_string(seconds) + ",\"d\":100}");
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({320, 400});
    ImGui::Begin("karaoke-test", nullptr, ImGuiWindowFlags_NoDecoration);
    ImGui::BeginChild("lines", {280, 360});
    som::KaraokeLyrics(fonts, lyrics, ImGui::GetContentRegionAvail().x, motion);
    const float scroll = ImGui::GetScrollY();
    ImGui::EndChild();
    ImGui::End();
    ImGui::Render();
    for (ImDrawList* list : ImGui::GetDrawData()->CmdLists)
      for (const ImDrawVert& v : list->VtxBuffer)
        Check(std::isfinite(v.pos.x) && std::isfinite(v.pos.y), "karaoke geometry must remain finite");
    return scroll;
  };
  frame(0, true);
  frame(0, true);
  for (int i = 0; i < 90; ++i) frame(55, true);
  const float later = frame(55, true);
  Check(later > 300, "live lyrics must follow playback down the panel");
  Check(std::fabs(frame(55, true) - later) < 1, "paused lyrics must settle instead of drifting");
  frame(5, false);
  const float earlier = frame(5, false);
  Check(earlier < later, "backward seeking and reduced motion must reposition to the earlier line");
  som::g.lyricsFollow = false;
  frame(80, true);
  Check(std::fabs(frame(80, true) - earlier) < 1, "manual reading must suspend automatic following");
  ImGui::DestroyContext();
}

static void TestFullLyrics() {
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {900, 700};
  io.DeltaTime = 1.0f / 60;
  auto* font = io.Fonts->AddFontDefault();
  unsigned char* pixels;
  int width, height;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  som::AppApplyStyle(1);
  som::LyricsPage lyrics;
  for (int i = 0; i < 30; ++i) lyrics.lines.push_back({i * 4.0, i % 7 == 3 ? "" : "A big full-screen lyric line that wraps"});
  som::g.player = som::Player{};
  som::g.player.Restore(Song(93001));
  som::g.fullScroll = 0;
  som::g.fullManualAt = -100;
  const ImVec2 min{450, 60}, max{850, 640};
  const auto frame = [&](double seconds, bool snap) {
    som::g.player.OnMessage("{\"ev\":\"time\",\"t\":" + std::to_string(seconds) + ",\"d\":200}");
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({900, 700});
    ImGui::Begin("full-test", nullptr, ImGuiWindowFlags_NoDecoration);
    som::FullLyrics(ImGui::GetWindowDrawList(), font, 26, lyrics, min, max, true, snap);
    ImGui::End();
    ImGui::Render();
    for (ImDrawList* list : ImGui::GetDrawData()->CmdLists)
      for (const ImDrawVert& v : list->VtxBuffer)
        Check(std::isfinite(v.pos.x) && std::isfinite(v.pos.y), "full lyrics geometry must remain finite");
    return som::g.fullScroll;
  };
  const float intro = frame(0, true);
  Check(intro < 0, "before the first line, the first line waits at the anchor below the top");
  const float jumped = frame(80, false);
  for (int i = 0; i < 120; ++i) frame(80, false);
  const float settled = frame(80, false);
  Check(jumped > intro && settled > 400, "a big seek jumps the lyrics to the current line");
  for (int i = 0; i < 60; ++i) frame(84, false);
  const float next = frame(84, false);
  Check(next > settled, "lyrics follow playback to the next line");
  io.AddMousePosEvent(600, 300);
  frame(84, false);
  io.AddMouseWheelEvent(0, 3);
  frame(84, false);
  const float read = frame(85, false);
  Check(read < next - 100, "scrolling reads back without being pulled to the current line");
  som::g.fullManualAt = ImGui::GetTime() - 10;
  for (int i = 0; i < 120; ++i) frame(85, false);
  Check(std::fabs(frame(85, false) - next) < 2, "following resumes after a pause in scrolling");
  ImGui::DestroyContext();
}

int main() {
  try {
    TestQueue();
    TestPlayback();
    TestQueueInteraction();
    TestFullQueueInteraction();
    TestKaraokeScrolling();
    TestFullLyrics();
    std::cout << "Queue, playback and drag regression tests passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
