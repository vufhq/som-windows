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
som::Settings som::LoadSettings() { return {}; }
void som::SaveSettings(const Settings&) {}

// Queue tests do not contact the catalog/match services or create an embedded browser.
namespace som::net {
std::vector<Callback> lyricsRequests;
void Get(std::string url, Callback done, Callback, bool) {
  if (url.rfind("https://lrclib.net/", 0) == 0) lyricsRequests.push_back(std::move(done));
}
void Pump() {}
std::string UrlEncode(std::string_view value) { return std::string(value); }
}
void som::PlayerHost::Send(const std::string&) {}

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
  som::Fonts fonts{font, font, font, font, font, font, font};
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

static void TestLyrics() {
  using namespace som;
  som::Song a = ::Song(91001), b = ::Song(91002);
  Check(catalog::GetLyrics(a).state == Load::Loading, "lyrics load on demand");
  catalog::GetLyrics(a);
  Check(net::lyricsRequests.size() == 1, "duplicate frames must not duplicate lyric requests");
  catalog::GetLyrics(b);
  net::Response found{200, R"({"plainLyrics":"First line\nSecond line","syncedLyrics":"[00:02.50]First line\n[00:06]Second line","instrumental":false})"};
  net::lyricsRequests[0](found);
  Check(catalog::GetLyrics(a).text == "First line\nSecond line" && catalog::GetLyrics(b).state == Load::Loading,
        "late lyrics remain attached to the requested song");
  Check(catalog::GetLyrics(a).lines.size() == 2 && catalog::GetLyrics(a).lines[0].time == 2.5,
        "timed lyrics must be retained with plain lyrics");
  net::Response failed{503, "unavailable"};
  net::lyricsRequests[1](failed);
  Check(catalog::GetLyrics(b).state == Load::Failed, "network errors allow retry");
  catalog::RetryLyrics(b.id);
  catalog::GetLyrics(b);
  net::Response missing{404, "{}"};
  net::lyricsRequests[2](missing);
  Check(catalog::GetLyrics(b).state == Load::Ready && catalog::GetLyrics(b).text.empty(),
        "missing lyrics are distinct from a network error");
  catalog::RetryLyrics(b.id);
  catalog::GetLyrics(b);
  net::Response instrumental{200, R"({"plainLyrics":null,"instrumental":true})"};
  net::lyricsRequests[3](instrumental);
  Check(catalog::GetLyrics(b).instrumental, "instrumentals are identified");
  net::lyricsRequests.clear();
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
  som::Fonts fonts{font, font, font, font, font, font, font};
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

int main() {
  const auto directory = std::filesystem::temp_directory_path() / ("som-model-tests-" + std::to_string(GetCurrentProcessId()));
  testProfile = directory.wstring();
  try {
    TestQueue();
    TestHistory();
    TestQueueInteraction();
    TestLyrics();
    TestLyricTiming();
    TestKaraokeScrolling();
    std::filesystem::remove_all(directory);
    std::cout << "Queue model, drag/remove interaction, album-history, and lyrics regression tests passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::filesystem::remove_all(directory);
    std::cerr << error.what() << '\n';
    return 1;
  }
}
