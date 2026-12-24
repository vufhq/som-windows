#define IMGUI_DEFINE_MATH_OPERATORS // before the first imgui.h, for ui.cpp below
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <functional>
#include <iostream>
#include <stdexcept>
#include "fake_speakers.h"
#include "fake_subsonic.h"
#include "files.h"

// Submit the actual queue drawer with synthetic ImGui input, without a D3D window.
#include "../src/ui.cpp"

namespace som::artwork {
void Init(ID3D11Device*) {}
void BeginFrame() {}
void Shutdown() {}
void SetCovers(Covers) {}
void ForgetCovers() {}
ImTextureID Get(const std::string&, float, float* fade) { if (fade) *fade = 1; return 0; }
bool Animating() { return false; }
}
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

// A listener whose server never answers, so anything can be queued.
static void NewListener() {
  som::AppModel::Outside outside;
  outside.speakers = [] { return std::make_unique<fake::Speakers>(std::make_shared<fake::Heard>()); };
  outside.music = [](som::net::Request, som::CancelToken) { return som::async::Promise<som::net::Response>().GetTask(); };
  outside.project.reset();
  som::g.app = std::make_unique<som::AppModel>(std::move(outside));
  som::g.app->musicServer.SetConfig(fixtures::ServerConfig());
  som::g.app->serverIndex.SettingsChanged();
  som::catalog::g_catalog = &som::g.app->catalog;
  som::catalog::g_lyrics = &som::g.app->lyrics;
  som::library::g_library = &som::g.app->library;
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
  NewListener();
  som::g.app->player.Play({Song(1), Song(2), Song(2), Song(3)}, 0);
  const auto initial = som::g.app->player.Queue();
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
  Check(som::g.app->player.Queue().back().id == initial[0].id && som::g.app->player.Current()->id == 1,
        "dragging a duplicate row to the bottom must reorder it without playing it");
  io.AddMousePosEvent(331, firstY + 27);
  frame();
  io.AddMouseButtonEvent(0, true);
  frame();
  io.AddMouseButtonEvent(0, false);
  frame();
  Check(som::g.app->player.Queue().size() == 2 && som::g.app->player.Queue().front().song.id == 3 &&
        som::g.app->player.Current()->id == 1, "remove button must remove only its row without starting playback");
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
  NewListener();
  som::g.app->player.Play({Song(1), Song(2), Song(2), Song(3)}, 0);
  const auto initial = som::g.app->player.Queue();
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
  const auto queue = som::g.app->player.Queue();
  Check(queue.size() == 3 && queue[0].id == initial[2].id && queue[1].id == initial[0].id && som::g.app->player.Current()->id == 1,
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
  NewListener();
  som::g.app->player.Restore(Song(92001));
  som::g.lyricsFollow = true;
  som::g.lyricsLastTime = -100;
  const auto frame = [&](double seconds, bool motion) {
    som::g.app->player.OnMessage("{\"ev\":\"time\",\"t\":" + std::to_string(seconds) + ",\"d\":100}");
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
  NewListener();
  som::g.app->player.Restore(Song(93001));
  som::g.fullScroll = 0;
  som::g.fullManualAt = -100;
  const ImVec2 min{450, 60}, max{850, 640};
  const auto frame = [&](double seconds, bool snap) {
    som::g.app->player.OnMessage("{\"ev\":\"time\",\"t\":" + std::to_string(seconds) + ",\"d\":200}");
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
    const auto profile = std::filesystem::temp_directory_path() / ("som-model-tests-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(profile);
    som::files::SetProfile(profile.wstring());
    TestQueueInteraction();
    TestFullQueueInteraction();
    TestKaraokeScrolling();
    TestFullLyrics();
    som::g.app.reset();
    std::error_code ignored;
    std::filesystem::remove_all(profile, ignored);
    std::cout << "Queue and lyrics interface tests passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
