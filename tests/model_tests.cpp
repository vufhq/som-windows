#define IMGUI_DEFINE_MATH_OPERATORS // before the first imgui.h, for ui.cpp below
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "player.h"
#include "net.h"
#include "webview.h"

// Exercise the production persistence code in an isolated temporary profile.
// Include it here so the known-folder lookup can be replaced without a production test hook.
static std::wstring testProfile;
static HRESULT TestKnownFolderPath(REFKNOWNFOLDERID, DWORD, HANDLE, PWSTR* out) {
  const size_t bytes = (testProfile.size() + 1) * sizeof(wchar_t);
  *out = static_cast<PWSTR>(CoTaskMemAlloc(bytes));
  if (!*out) return E_OUTOFMEMORY;
  memcpy(*out, testProfile.c_str(), bytes);
  return S_OK;
}
#define SHGetKnownFolderPath TestKnownFolderPath
#include "../src/library.cpp"
#include "../src/player.cpp"
#include "../src/settings.cpp"
#include "../src/update.cpp"
#undef SHGetKnownFolderPath

// Submit the actual queue drawer with synthetic ImGui input, without a D3D window.
#include "../src/ui.cpp"

namespace som::artwork {
void Init(ID3D11Device*) {}
void BeginFrame() {}
void Shutdown() {}
ImTextureID Get(const std::string&, float, float* fade) { if (fade) *fade = 1; return 0; }
bool Animating() { return false; }
}
// Queue tests do not contact the catalog/match services or create an embedded browser.
namespace som::net {
struct Request { std::string url; Callback done, onWorker; };
std::vector<Request> lyricsRequests, matchRequests, updateRequests;
void Get(std::string url, Callback done, Callback onWorker, bool) {
  if (url.rfind("https://lrclib.net/", 0) == 0) lyricsRequests.push_back({url, std::move(done), {}});
  else if (url.rfind("https://som.test/api/match", 0) == 0) matchRequests.push_back({url, std::move(done), {}});
  else if (url.rfind("https://updates.som.test/", 0) == 0) updateRequests.push_back({url, std::move(done), std::move(onWorker)});
}
void Post(std::string, std::string, Callback done, bool, std::string) {
  // Login is not exercised here; answer any attempt with the API's invalid-credentials reply.
  Response r; r.status = 401; r.body = "{\"error\":\"Invalid email or password.\"}";
  if (done) done(r);
}
void Pump() {}
std::string UrlEncode(std::string_view value) { return std::string(value); }
std::string ApiBase() { return "https://som.test"; }
std::string SupabaseUrl() { return "https://auth.som.test"; }
std::string SupabaseAnonKey() { return "test-key"; }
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

static void TestHistory() {
  namespace lib = som::library;
  const auto path = std::filesystem::path(testProfile) / L"som" / L"library.json";
  std::filesystem::create_directories(path.parent_path());
  {
    std::ofstream file(path);
    file << "{\"version\":1,\"liked\":[" << som::catalog::SongJson(Song(7))
         << "],\"recent\":[" << som::catalog::SongJson(Song(3, 20)) << ','
         << som::catalog::SongJson(Song(2, 10)) << ',' << som::catalog::SongJson(Song(1, 20)) << "]}";
  }
  lib::Load();
  Check(lib::RecentAlbums().size() == 2 && lib::RecentAlbums()[0].id == 20, "migrate old history newest-first with distinct albums");
  lib::AddRecent(Song(4, 10));
  Check(lib::RecentAlbums()[0].id == 10, "replayed album moves to front");
  lib::AddRecent(Song(5, 0));
  Check(lib::RecentAlbums().size() == 2, "ignore songs with no album ID");
  for (int i = 100; i < 150; ++i) lib::AddRecent(Song(i, 10));
  lib::Load();
  Check(lib::Recent().size() == 40 && lib::RecentAlbums().size() == 2,
        "persist albums independently of the 40-song history");
  Check(lib::Liked().size() == 1 && lib::IsLiked(7), "migration preserves liked songs and repeated loads do not duplicate them");
  for (int i = 200; i < 245; ++i) lib::AddRecent(Song(i, i));
  lib::Load();
  Check(lib::RecentAlbums().size() == 40 && lib::RecentAlbums().front().id == 244 &&
        lib::RecentAlbums().back().id == 205, "album history is bounded and newest-first after restart");

  lib::ToggleLike(Song(244, 244));
  lib::RemoveRecent(244);
  lib::RemoveRecentAlbum(243);
  Check(!lib::IsRecent(244) && lib::IsRecent(243) && lib::IsRecentAlbum(244) && !lib::IsRecentAlbum(243),
        "songs and albums leave the history independently");
  lib::Load();
  Check(!lib::IsRecent(244) && !lib::IsRecentAlbum(243) && lib::IsLiked(244), "removals persist and never touch likes");
  while (!lib::RecentAlbums().empty()) lib::RemoveRecentAlbum(lib::RecentAlbums().front().id);
  lib::Load();
  Check(!lib::Recent().empty() && lib::RecentAlbums().empty(), "removed albums must not be rebuilt from recent songs");
  lib::ClearRecent();
  lib::Load();
  Check(lib::Recent().empty() && lib::RecentAlbums().empty() && lib::IsLiked(244) && lib::IsLiked(7), "clearing the history keeps liked songs");
}

static void TestSettings() {
  std::filesystem::create_directories(testProfile);
  som::Settings s = som::LoadSettings();
  Check(s.accent == "white" && s.autoUpdate, "settings start with the white accent and automatic updates");
  s.accent = "blue";
  s.autoUpdate = false;
  s.volume = 0.25f;
  som::SaveSettings(s);
  const som::Settings saved = som::LoadSettings();
  Check(saved.accent == "blue" && !saved.autoUpdate && std::fabs(saved.volume - 0.25f) < 0.001f, "settings survive a restart");
  theme::SetAccent("blue");
  Check(theme::Accent() == som::tokens::color::kAccentBlue && theme::OnAccent() == som::tokens::color::kInk, "an accent brings its own glyph colour");
  Check((theme::Accent(0.5f) >> IM_COL32_A_SHIFT) == 128, "the accent can be faded");
  theme::SetAccent("chartreuse");
  Check(theme::Accent() == som::tokens::color::kInk, "an unknown accent falls back to white");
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

static void TestLyrics() {
  using namespace som;
  som::Song a = ::Song(91001), b = ::Song(91002);
  Check(catalog::GetLyrics(a).state == Load::Loading, "lyrics load on demand");
  catalog::GetLyrics(a);
  Check(net::lyricsRequests.size() == 1, "duplicate frames must not duplicate lyric requests");
  catalog::GetLyrics(b);
  net::Response found{200, R"({"plainLyrics":"First line\nSecond line","syncedLyrics":"[00:02.50]First line\n[00:06]Second line","instrumental":false})"};
  net::lyricsRequests[0].done(found);
  Check(catalog::GetLyrics(a).text == "First line\nSecond line" && catalog::GetLyrics(b).state == Load::Loading,
        "late lyrics remain attached to the requested song");
  Check(catalog::GetLyrics(a).lines.size() == 2 && catalog::GetLyrics(a).lines[0].time == 2.5,
        "timed lyrics must be retained with plain lyrics");
  // Answers the latest request; answering may add another.
  const auto reply = [](int status, const char* body) {
    net::Response r{status, body};
    const auto done = net::lyricsRequests.back().done;
    done(r);
  };
  reply(503, "unavailable");
  Check(net::lyricsRequests.size() == 3 && net::lyricsRequests.back().url.find("/api/search?") != std::string::npos &&
        catalog::GetLyrics(b).state == Load::Loading, "a miss on the exact lookup is followed by a search");
  reply(200, "[]");
  Check(catalog::GetLyrics(b).state == Load::Failed, "service errors allow retry");
  catalog::RetryLyrics(b.id);
  catalog::GetLyrics(b);
  reply(0, "");
  Check(catalog::GetLyrics(b).state == Load::Failed && net::lyricsRequests.size() == 4, "no connection fails at once, without searching");
  catalog::RetryLyrics(b.id);
  catalog::GetLyrics(b);
  reply(404, "{}");
  reply(200, "[]");
  Check(catalog::GetLyrics(b).state == Load::Ready && catalog::GetLyrics(b).text.empty(),
        "missing lyrics are distinct from a network error");
  catalog::RetryLyrics(b.id);
  catalog::GetLyrics(b);
  reply(200, R"({"plainLyrics":null,"instrumental":true})");
  Check(catalog::GetLyrics(b).instrumental, "instrumentals are identified");

  // iTunes' decorated title is searched cleaned first, then as it is.
  som::Song c = ::Song(91003);
  c.title = "Deuces (Remix) [feat. Kanye West]";
  c.artist = "Chris Brown & Tyga";
  c.durationMs = 231000;
  catalog::GetLyrics(c);
  reply(404, "{}");
  Check(net::lyricsRequests.back().url.find("track_name=Deuces&artist_name=Chris Brown") != std::string::npos &&
        net::lyricsRequests.back().url.ends_with("Chris Brown"), "search uses the cleaned title and lead artist");
  reply(200, R"([{"duration":100,"syncedLyrics":"[00:01]wrong"},{"duration":300,"syncedLyrics":"[00:01]wrong"}])");
  Check(net::lyricsRequests.back().url.find("(Remix)") != std::string::npos, "then the title as iTunes has it");
  reply(200, R"([{"duration":230,"plainLyrics":"plain"},{"duration":233.4,"plainLyrics":"words","syncedLyrics":"[00:01]words"}])");
  Check(catalog::GetLyrics(c).state == Load::Ready && catalog::GetLyrics(c).lines.size() == 1 && catalog::GetLyrics(c).text == "words",
        "synced lyrics of about the right length win");
  net::lyricsRequests.clear();
}

static void TestLyricsMatching() {
  using namespace som;
  Check(catalog::CleanTitle("Deuces (Remix) [feat. Kanye West, Drake]") == "Deuces" && catalog::CleanTitle("Song - Single") == "Song" &&
        catalog::CleanTitle("(Intro)") == "(Intro)" && catalog::CleanTitle("Open (never closed") == "Open (never closed", "decorated titles are cleaned");
  Check(catalog::LeadArtist("Chris Brown & Tyga") == "Chris Brown" && catalog::LeadArtist("Katy Perry FEAT. Kanye West") == "Katy Perry" &&
        catalog::LeadArtist("Lil Nas X") == "Lil Nas X", "the lead artist is found");
  const auto pick = [](const char* json) { return catalog::PickLyrics(json::Value::Parse(json), 231); };
  Check(pick(R"([{"duration":230,"plainLyrics":"p"},{"duration":300,"syncedLyrics":"s"},{"duration":232,"syncedLyrics":"s"}])") == 2,
        "synced and closest in length wins");
  Check(pick(R"([{"duration":300,"syncedLyrics":"s"},{"duration":100,"syncedLyrics":"s"}])") == -1, "several distant results are ambiguous");
  Check(pick(R"([{"duration":231},{"duration":300,"syncedLyrics":"s"}])") == 1, "a lone result with lyrics counts");
  Check(pick("[]") == -1 && pick("{}") == -1, "no results, no lyrics");
}

static void TestLyricTiming() {
  using namespace som::catalog;
  const auto lines = ParseSyncedLyrics("[ar:Artist]\r\n[00:10.250][00:20.25]Repeated\r\n"
      "[00:05]First\n[00:10.25]Harmony\n[00:15]\n[bad]Ignored\n[00:61]Invalid\n[offset:+250]");
  Check(lines.size() == 4 && lines[0].time == 4.75 && lines[1].time == 10,
        "LRC timestamps must sort and honor a late global offset");
  Check(lines[1].text == "Repeated\nHarmony" && lines[2].text.empty() && lines[3].text == "Repeated",
        "merge simultaneous voices, preserve instrumental breaks and repeated timestamps");
  Check(ActiveLyricLine(lines, 0) == -1 && ActiveLyricLine(lines, 4.75) == 0 &&
        ActiveLyricLine(lines, 14.75) == 2 && ActiveLyricLine(lines, 30) == 3 &&
        ActiveLyricLine(lines, 5) == 0, "lyric selection handles intro, exact boundaries and backward seeks");
  Check(ParseSyncedLyrics("[00:nan]Bad\n[00:inf]Bad\n[-1:05]Bad\nplain text").empty(),
        "invalid LRC must fall back to plain lyrics");
  const auto shifted = ParseSyncedLyrics("[00:00.1]Start\n[offset:-500]");
  Check(shifted.size() == 1 && std::fabs(shifted[0].time - 0.6) < 0.0001,
        "negative offsets delay timestamps");
  Check(ActiveLyricLine({}, 0) == -1, "empty lyrics have no current line");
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

static void TestUpdates() {
  using namespace som;
  namespace up = som::update;
  Check(up::CompareVersions("0.10.0", "0.9.2") > 0 && up::CompareVersions("1.0", "1.0.0") == 0 &&
        up::CompareVersions("0.3.0", "0.4.0") < 0, "versions compare numerically, part by part");
  up::Manifest m;
  const std::string hash(64, 'a');
  Check(up::ParseManifest("\xEF\xBB\xBF{\"version\":\"0.5.0\",\"url\":\"https://x.test/som-setup-0.5.0.exe\",\"sha256\":\"" +
                          std::string(64, 'A') + "\"}", m) && m.sha256 == hash && m.version == "0.5.0",
        "a manifest (even with a byte-order mark) is read, its hash lowercased");
  Check(!up::ParseManifest("{\"version\":\"0.5.0\",\"url\":\"http://x.test/a.exe\",\"sha256\":\"" + hash + "\"}", m),
        "remote installers must come over https");
  Check(up::ParseManifest("{\"version\":\"0.5.0\",\"url\":\"http://127.0.0.1:8000/a.exe\",\"sha256\":\"" + hash + "\"}", m),
        "loopback http is allowed for local testing");
  Check(!up::ParseManifest("{\"version\":\"0.5.0\",\"url\":\"https://x.test/a.exe\",\"sha256\":\"abc\"}", m) &&
        !up::ParseManifest("{\"version\":\"v1\",\"url\":\"https://x.test/a.exe\",\"sha256\":\"" + hash + "\"}", m) &&
        !up::ParseManifest("<html>", m), "malformed manifests are rejected");

  // The check and download flow, against stubbed responses. SHA-256 of "installer".
  const std::string payload = "installer";
  const std::string digest = "9c0d294c05fc1d88d698034609bb81c0c69196327594e4c69d2915c80fd9850c";
  _putenv_s("SOM_UPDATE_URL", "https://updates.som.test/latest.json");
  up::Init(false);
  Check(up::Available() && up::GetState() == up::State::Idle, "SOM_UPDATE_URL makes a build updatable");
  up::Check(true);
  Check(net::updateRequests.size() == 1 && up::GetState() == up::State::Checking, "a manual check fetches the manifest");
  net::Response sameVersion{200, "{\"version\":\"" SOM_VERSION "\",\"url\":\"https://updates.som.test/a.exe\",\"sha256\":\"" + hash + "\"}"};
  net::updateRequests[0].done(sameVersion);
  Check(up::GetState() == up::State::UpToDate, "the running version is up to date");

  up::Check(true);
  net::Response newer{200, "{\"version\":\"999.0.0\",\"url\":\"https://updates.som.test/som-setup.exe\",\"sha256\":\"" + hash + "\"}"};
  net::updateRequests[1].done(newer);
  Check(up::GetState() == up::State::Downloading && net::updateRequests.size() == 3 && up::AvailableVersion() == "999.0.0",
        "a newer version is downloaded");
  net::Response tampered{200, payload};
  net::updateRequests[2].onWorker(tampered);
  net::updateRequests[2].done(tampered);
  Check(up::GetState() == up::State::Failed, "an installer whose hash does not match is discarded");

  up::Check(false);
  net::Response signedOff{200, "{\"version\":\"999.0.0\",\"url\":\"https://updates.som.test/som-setup.exe\",\"sha256\":\"" + digest + "\"}"};
  net::updateRequests[3].done(signedOff);
  net::Response genuine{200, payload};
  net::updateRequests[4].onWorker(genuine);
  net::updateRequests[4].done(genuine);
  const auto saved = std::filesystem::path(testProfile) / L"som" / L"updates" / L"som-setup-999.0.0.exe";
  Check(up::GetState() == up::State::Ready && !up::LastCheckManual() && std::filesystem::file_size(saved) == payload.size(),
        "a verified installer is saved and waits for exit");
  up::Check(true);
  Check(net::updateRequests.size() == 5, "no further checks once an update is ready");
  up::Init(false);
  Check(!std::filesystem::exists(saved), "installers left from an earlier update are cleared at launch");
  _putenv_s("SOM_UPDATE_URL", "");
  net::updateRequests.clear();
}

int main() {
  const auto directory = std::filesystem::temp_directory_path() / ("som-model-tests-" + std::to_string(GetCurrentProcessId()));
  testProfile = directory.wstring();
  try {
    TestQueue();
    TestHistory();
    TestSettings();
    TestPlayback();
    TestQueueInteraction();
    TestFullQueueInteraction();
    TestLyrics();
    TestLyricsMatching();
    TestLyricTiming();
    TestKaraokeScrolling();
    TestFullLyrics();
    TestUpdates();
    std::filesystem::remove_all(directory);
    std::cout << "Queue model, playback, drag/remove interaction, history, settings, lyrics, full-player, and update regression tests passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::filesystem::remove_all(directory);
    std::cerr << error.what() << '\n';
    return 1;
  }
}
