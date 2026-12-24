// What Windows' media controls are told, and what their buttons do. No tests for these on the Mac: they are only
// in the iPhone app, which has none.
#include "test.h"
#include <cmath>
#include "fake_subsonic.h"
#include "now_playing.h"
#include "server_index.h"

using namespace som;
using namespace fixtures;
using S = std::string;

namespace {

struct Host : PlayerHost {
  std::function<void(const S&)> onMessage;
  std::vector<json::Value> commands;
  void Attach(std::function<void(const S&)> fn) override { onMessage = std::move(fn); }
  void Send(const S& text) override { commands.push_back(json::Value::Parse(text)); }
  int Count(const S& cmd) const { return (int)std::count_if(commands.begin(), commands.end(), [&](const json::Value& c) { return c["cmd"].Str() == cmd; }); }
};

struct Controls : SystemControls {
  std::vector<Track> tracks;
  std::vector<bool> states;
  std::vector<std::pair<double, double>> times;
  int cleared = 0;
  void ShowTrack(const Track& track) override { tracks.push_back(track); }
  void ShowPlaying(bool playing) override { states.push_back(playing); }
  void ShowTime(double duration, double elapsed) override { times.push_back({duration, elapsed}); }
  void Clear() override { ++cleared; }
};

struct Rig {
  FakeServer server;
  Host audio;
  MusicServer music{server.Fetch()};
  ServerIndex index{music};
  Player player{&index};
  Controls controls;
  std::vector<std::pair<S, int>> asked;
  std::vector<async::Promise<std::optional<S>>> covers;
  NowPlaying shown{player, controls, [this](S artwork, int size) { asked.push_back({artwork, size}); covers.emplace_back(); return covers.back().GetTask(); }};
  Rig() {
    for (int i = 1; i <= 3; ++i) {
      server.entries.push_back(MakeEntry("s" + std::to_string(i), "Song " + std::to_string(i), "Mara Quill", "Low Tide", 200));
      server.entries.back().coverArt = server.entries.back().albumId = "al-1";
      server.entries.back().track = i;
    }
    music.SetConfig(ServerConfig());
    player.Attach(&audio);
    audio.onMessage(R"({"ev":"ready"})");
    test::Wait(index.RefreshList(ServerIndex::Refresh::Full));
  }
  std::vector<Song> Songs() const { return index.Albums().at(0).songs; }
  // Starts the list, and has the host say it plays.
  bool Start(int at = 0) {
    player.Play(Songs(), at);
    if (!test::Until([&] { return audio.Count("load") > 0; }, 2)) return false;
    Say("playing");
    shown.Update();
    return true;
  }
  void Say(const S& state) { audio.onMessage(R"({"ev":"state","state":")" + state + R"("})"); }
  void Time(double at, double duration) { audio.onMessage(R"({"ev":"time","t":)" + std::to_string(at) + R"(,"d":)" + std::to_string(duration) + "}"); shown.Update(); }
};

} // namespace

TEST(now_playing, NothingIsShownUntilASongLoads) {
  Rig rig;
  rig.shown.Update();
  rig.player.Restore(rig.Songs()[0]); // last session's song, not playing
  rig.shown.Update();
  CHECK(rig.controls.tracks.empty() && !rig.shown.Showing());
  REQUIRE(rig.Start());
  CHECK(rig.shown.Showing());
  REQUIRE(rig.controls.tracks.size() == 1);
  CHECK_EQ(rig.controls.tracks[0].title, rig.Songs()[0].title);
  CHECK_EQ(rig.controls.tracks[0].artist, rig.Songs()[0].artist);
  CHECK_EQ(rig.controls.tracks[0].album, rig.Songs()[0].album);
  CHECK(rig.controls.states == std::vector<bool>{true});
}

TEST(now_playing, OnlyChangesAreSent) {
  Rig rig;
  REQUIRE(rig.Start());
  rig.Time(0, 200);
  const size_t times = rig.controls.times.size();
  CHECK_EQ(rig.controls.times.back().first, 200.0);
  for (int i = 0; i < 20; ++i) rig.shown.Update();
  CHECK_EQ(rig.controls.times.size(), times); // the clock runs by itself
  CHECK_EQ(rig.controls.tracks.size(), 1u);
  rig.player.Seek(90);
  rig.shown.Update();
  REQUIRE(rig.controls.times.size() == times + 1);
  CHECK(std::abs(rig.controls.times.back().second - 90) < 0.5);
  rig.player.Pause();
  rig.Say("paused");
  rig.shown.Update();
  CHECK(rig.controls.states == (std::vector<bool>{true, false}));
  CHECK_EQ(rig.controls.tracks.size(), 1u);
}

TEST(now_playing, TheCoverFollowsWhenItArrives) {
  Rig rig;
  REQUIRE(rig.Start());
  REQUIRE(test::Until([&] { return rig.asked.size() == 1; }, 1));
  CHECK_EQ(rig.asked[0].first, S("som-server-cover:al-1"));
  CHECK_EQ(rig.asked[0].second, 600);
  CHECK(!rig.controls.tracks[0].cover);
  rig.covers[0].Resolve(S("picture"));
  REQUIRE(test::Until([&] { return rig.controls.tracks.size() == 2; }, 1));
  REQUIRE(rig.controls.tracks[1].cover != nullptr);
  CHECK_EQ(*rig.controls.tracks[1].cover, S("picture"));
  for (int i = 0; i < 5; ++i) rig.shown.Update();
  CHECK_EQ(rig.asked.size(), 1u);
}

TEST(now_playing, ACoverThatComesTooLateIsNotShown) {
  Rig rig;
  REQUIRE(rig.Songs().size() > 1);
  REQUIRE(rig.Start());
  REQUIRE(test::Until([&] { return rig.asked.size() == 1; }, 1));
  rig.player.Next();
  rig.shown.Update();
  REQUIRE(test::Until([&] { return rig.asked.size() == 2; }, 1));
  const size_t tracks = rig.controls.tracks.size();
  rig.covers[0].Resolve(S("the last song's"));
  test::Until([] { return false; }, 0.05);
  CHECK_EQ(rig.controls.tracks.size(), tracks);
  CHECK(!rig.controls.tracks.back().cover);
  rig.covers[1].Resolve(std::nullopt); // and none at all is all right
  test::Until([] { return false; }, 0.05);
  CHECK_EQ(rig.controls.tracks.size(), tracks);
}

TEST(now_playing, TheButtonsDriveThePlayer) {
  Rig rig;
  rig.controls.onButton(SystemControls::Button::Play); // no song: nothing
  CHECK_EQ(rig.audio.Count("play"), 0);
  REQUIRE(rig.Start());
  rig.Time(0, 200);
  rig.controls.onButton(SystemControls::Button::Play); // it already is
  CHECK(rig.player.ShowPlaying());
  rig.controls.onButton(SystemControls::Button::Pause);
  CHECK(!rig.player.ShowPlaying());
  rig.controls.onButton(SystemControls::Button::Pause); // not the other way round
  CHECK(!rig.player.ShowPlaying());
  rig.controls.onButton(SystemControls::Button::Play);
  CHECK(rig.player.ShowPlaying());
  rig.controls.onSeek(42);
  CHECK(std::abs(rig.player.DisplayTime() - 42) < 0.5);
  rig.controls.onButton(SystemControls::Button::Next);
  CHECK_EQ(rig.player.Current()->title, rig.Songs()[1].title);
  rig.controls.onButton(SystemControls::Button::Previous);
  CHECK_EQ(rig.player.Current()->title, rig.Songs()[0].title);
}

TEST(now_playing, ItIsClearedWithThePlayer) {
  Rig rig;
  {
    Host audio;
    Player player(&rig.index);
    player.Attach(&audio);
    audio.onMessage(R"({"ev":"ready"})");
    Controls controls;
    {
      NowPlaying shown(player, controls, [](S, int) { return Task<std::optional<S>>::Of(std::nullopt); });
      shown.Update();
    }
    CHECK_EQ(controls.cleared, 0); // nothing was ever shown
    {
      NowPlaying shown(player, controls, [](S, int) { return Task<std::optional<S>>::Of(std::nullopt); });
      player.Play(rig.Songs(), 0);
      shown.Update();
      CHECK(shown.Showing());
    }
    CHECK_EQ(controls.cleared, 1);
    CHECK(!controls.onButton && !controls.onSeek);
  }
}
