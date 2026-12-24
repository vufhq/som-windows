#include "test.h"
#include <cmath>
#include <limits>
#include "fake_subsonic.h"
#include "player.h"
#include "server_index.h"

using namespace som;
using namespace fixtures;
using S = std::string;
using M = MusicServer;
using Numbers = std::vector<int64_t>;

namespace {

struct Host : PlayerHost {
  std::function<void(const S&)> onMessage;
  std::vector<json::Value> commands;
  void Attach(std::function<void(const S&)> fn) override { onMessage = std::move(fn); }
  void Send(const S& text) override {
    bool ok = false;
    commands.push_back(json::Value::Parse(text, &ok));
    if (!ok) test::Fail(__FILE__, __LINE__, "invalid player command: " + text);
  }
  std::vector<json::Value> Loads() const { std::vector<json::Value> out; for (const auto& c : commands) if (c["cmd"].Str() == "load") out.push_back(c); return out; }
};

// A player with its host attached and ready, and a fake music server.
struct Rig {
  FakeServer server;
  double now = 1000;
  Host audio;
  M music{server.Fetch(), [this] { return now; }};
  std::unique_ptr<ServerIndex> index;
  std::unique_ptr<Player> player;
  explicit Rig(std::optional<M::Configuration> configuration = ServerConfig()) {
    music.SetConfig(std::move(configuration));
    index = std::make_unique<ServerIndex>(music);
    player = std::make_unique<Player>(index.get());
    player->Attach(&audio);
    audio.onMessage(R"({"ev":"ready"})");
  }
  void Sync() { test::Wait(index->RefreshList(ServerIndex::Refresh::Full)); }
  bool Loads(size_t count) { return test::Until([&] { return audio.Loads().size() == count; }, 2); }
  S Url(size_t load) const { return audio.Loads()[load]["url"].Str(); }
};
std::optional<M::Configuration> TwoRoutes(std::optional<M::AccessToken> access = {}) { return M::Configuration::Make(kServer, kAway, kKey, access); }

// A player whose server never answers: som can't tell yet what's on it, so anything can be queued.
struct Silent {
  M music{[](net::Request, CancelToken) { return Task<net::Response>::Of(NoAnswer()); }};
  std::unique_ptr<ServerIndex> index;
  std::unique_ptr<Player> player;
  Silent() {
    music.SetConfig(ServerConfig());
    index = std::make_unique<ServerIndex>(music);
    player = std::make_unique<Player>(index.get());
  }
  Player* operator->() { return player.get(); }
};

Numbers QueueOf(const Player& p) { Numbers out; for (const auto& item : p.Queue()) out.push_back(item.song.id); return out; }
void Pause(double seconds) { test::Wait(async::Sleep(seconds)); }

} // namespace

// --- QueueTests

TEST(player, DuplicateEntriesMoveAndRemoveIndependently) {
  Silent player;
  player->Restore(MakeSong(1));
  for (int id : {2, 2, 3}) player->AddToQueue(MakeSong(id));
  const auto original = player->Queue();
  CHECK(std::set<uint64_t>({original[0].id, original[1].id, original[2].id}).size() == 3);
  player->MoveQueued(original[2].id, original[0].id);
  CHECK_EQ(QueueOf(*player.player), (Numbers{3, 2, 2}));
  player->RemoveQueued(original[0].id);
  const auto left = player->Queue();
  CHECK(left.size() == 2 && left[0].id == original[2].id && left[1].id == original[1].id);
  CHECK(player->Current()->id == 1 && player->PlayedSongs().empty());
}

TEST(player, ShuffleDoesNotResurrectRemovedEntries) {
  Silent player;
  player->Restore(MakeSong(1));
  for (int id = 2; id <= 7; ++id) player->AddToQueue(MakeSong(id));
  const auto removed = player->Queue()[2];
  player->ToggleShuffle();
  player->RemoveQueued(removed.id);
  player->ToggleShuffle();
  CHECK_EQ(QueueOf(*player.player), (Numbers{2, 3, 5, 6, 7}));
}

TEST(player, StaleQueueEditsAreIgnored) {
  Silent player;
  player->Restore(MakeSong(1));
  player->AddToQueue(MakeSong(2));
  const auto entry = player->Queue()[0];
  player->RemoveQueued(999);
  player->MoveQueued(entry.id, 999);
  player->PlayQueued(999);
  player->JumpAhead(-100);
  CHECK(player->Current()->id == 1 && player->Queue().size() == 1 && player->Queue()[0].id == entry.id);
}

TEST(player, MovingToEndAndPlayingByIdentity) {
  Silent player;
  player->Restore(MakeSong(1));
  for (int id = 2; id <= 4; ++id) player->AddToQueue(MakeSong(id));
  const auto entry = player->Queue()[0];
  player->MoveQueued(entry.id, 0);
  CHECK_EQ(QueueOf(*player.player), (Numbers{3, 4, 2}));
  player->PlayQueued(entry.id);
  CHECK(player->Current()->id == 2 && player->Queue().empty());
}

TEST(player, SeekClampsAndIgnoresNonfiniteValues) {
  Silent player;
  Host host;
  player->Attach(&host);
  host.onMessage(R"({"ev":"ready"})");
  player->Restore(MakeSong(1));
  player->Seek(-20);
  CHECK_EQ(player->DisplayTime(), 0.0);
  player->Seek(9999);
  CHECK_EQ(player->DisplayTime(), 180.0);
  player->Seek(std::numeric_limits<double>::quiet_NaN());
  CHECK_EQ(player->DisplayTime(), 180.0);
  CHECK_EQ(host.commands.back()["t"].Num(), 180.0);
}

// --- ServerPlaybackTests

TEST(player, SongsOnTheServerPlayThroughTheHost) {
  Rig rig;
  rig.server.Add(MakeSong(1));
  rig.player->Play({MakeSong(1)}, 0);
  REQUIRE(rig.Loads(1));
  CHECK_EQ(rig.Url(0), StreamUrl("lib-1"));
  CHECK(rig.audio.Loads()[0]["autoplay"].Bool() && rig.player->Loaded());
}

TEST(player, BeforeTheListLoadsASongTheServerDoesntHaveIsSkipped) {
  Rig rig;
  rig.server.Add(MakeSong(2));
  Song decorated = MakeSong(1);
  decorated.title = "Song 1 (feat. Guest)";
  decorated.artist = "Artist & Friend";
  rig.player->Play({decorated, MakeSong(2)}, 0);
  REQUIRE(rig.Loads(1));
  CHECK_EQ(rig.server.Queries(), (std::vector<S>{"Song 1 Artist", "Song 1", "Song 2 Artist"}));
  CHECK_EQ(rig.player->Current()->id, 2);
  CHECK_EQ(rig.player->Error(), S("“Song 1 (feat. Guest)” isn't on your server. Skipping to the next one."));
  CHECK_EQ(rig.Url(0), StreamUrl("lib-2"));
}

TEST(player, AnUnreachableServerSaysSoAndWaitsAMinute) {
  Rig rig;
  rig.server.isDown = true;
  rig.server.Add(MakeSong(1));
  rig.player->Play({MakeSong(1)}, 0);
  CHECK(test::Until([&] { return !rig.player->Error().empty(); }, 2));
  CHECK(rig.player->Error().starts_with("Couldn't reach your music server"));
  CHECK(!rig.player->ShowPlaying());
  CHECK(rig.server.checks.size() == 1 && rig.server.requests.empty()); // it didn't answer "what are you?"
  rig.server.isDown = false;
  rig.player->Toggle(); // still within the minute
  CHECK(test::Until([&] { return rig.player->ErrorSerial() == 2; }, 2));
  CHECK(rig.server.checks.size() == 1 && rig.audio.Loads().empty());
  rig.now += 61;
  rig.player->Toggle();
  CHECK(rig.Loads(1));
}

TEST(player, LateLibraryResponseCannotReplaceCurrentSong) {
  Rig rig;
  rig.server.Add(MakeSong(1));
  rig.server.Add(MakeSong(2));
  const auto gate = rig.server.held["Song 1"];
  rig.player->Play({MakeSong(1)}, 0);
  rig.player->Play({MakeSong(2)}, 0);
  CHECK(rig.Loads(1));
  gate.Resolve();
  CHECK(test::Until([&] { return rig.server.answered == 2; }, 2));
  Pause(0.05);
  CHECK(rig.audio.Loads().size() == 1 && rig.Url(0) == StreamUrl("lib-2"));
  CHECK(rig.player->Current()->id == 2 && rig.player->Loaded());
}

// The player's only way out is the music server: every request it causes goes to one of the listener's
// two addresses, and the access token travels only in headers, only to the away one.
TEST(player, PlaybackOnlyEverTalksToTheMusicServer) {
  Rig rig(TwoRoutes(M::AccessToken::Make("id.access", "s3cret-token")));
  rig.server.unreachableHosts = {"10.20.30.40"}; // away from home, so the away address is used
  rig.server.Add(MakeSong(1));
  rig.server.Add(MakeSong(3));
  rig.Sync();
  rig.player->Play({MakeSong(1), MakeSong(2), MakeSong(3)}, 0);
  REQUIRE(rig.Loads(1));
  rig.audio.onMessage(R"({"ev":"state","state":"playing"})");
  rig.player->Next();
  REQUIRE(rig.Loads(2));
  CHECK(!rig.server.seen.empty());
  for (const Asked& a : rig.server.seen) {
    CHECK(a.host == "10.20.30.40" || a.host == "music.example.com");
    CHECK(a.url.find("id.access") == S::npos && a.url.find("s3cret-token") == S::npos);
    CHECK_EQ(a.Header("CF-Access-Client-Secret"), S(a.host == "music.example.com" ? "s3cret-token" : ""));
  }
  for (const auto& load : rig.audio.Loads()) CHECK(load["url"].Str().starts_with("https://music.example.com/rest/stream?"));
  for (const auto& command : rig.audio.commands) {
    const S text = json::Write(command);
    CHECK(text.find("id.access") == S::npos && text.find("s3cret-token") == S::npos);
  }
  const auto headers = rig.music.HeadersFor(rig.Url(0));
  CHECK(headers.size() == 2 && headers[1].second == "s3cret-token");
}

TEST(player, PrefetchFindsTheNextSongAhead) {
  Rig rig;
  rig.server.Add(MakeSong(1));
  rig.server.Add(MakeSong(2));
  rig.player->Play({MakeSong(1), MakeSong(2)}, 0);
  REQUIRE(rig.Loads(1));
  rig.audio.onMessage(R"({"ev":"state","state":"playing"})");
  CHECK(test::Until([&] { return rig.server.answered == 2; }, 2));
  Pause(0.02);
  const size_t asked = rig.server.requests.size();
  rig.player->Next();
  REQUIRE(rig.audio.Loads().size() == 2); // already known, so it loads at once
  CHECK_EQ(rig.Url(1), StreamUrl("lib-2"));
  CHECK_EQ(rig.server.requests.size(), asked);
}

TEST(player, FailuresAreCountedAcrossTheQueue) {
  Rig rig; // nothing on the server
  rig.player->Play({MakeSong(1), MakeSong(2), MakeSong(3)}, 0);
  CHECK(test::Until([&] { return rig.server.requests.size() == 6; }, 2)); // two searches a song
  Pause(0.03);
  CHECK_EQ(rig.server.requests.size(), size_t(6));
  CHECK(rig.player->Current()->id == 3 && !rig.player->ShowPlaying());
  CHECK_EQ(rig.player->Error(), S("“Song 3” isn't on your server."));
  CHECK(rig.audio.Loads().empty());
}

TEST(player, AFileThatWontPlayIsSkipped) {
  Rig rig;
  rig.server.Add(MakeSong(1));
  rig.server.Add(MakeSong(2));
  rig.player->Play({MakeSong(1), MakeSong(2)}, 0);
  REQUIRE(rig.Loads(1));
  rig.audio.onMessage(R"({"ev":"error","code":"library_failed"})");
  REQUIRE(rig.Loads(2));
  CHECK(rig.Url(1) == StreamUrl("lib-2") && rig.audio.Loads()[1]["autoplay"].Bool());
  CHECK_EQ(rig.player->Error(), S("“Song 1” wouldn't play from your server. Skipping to the next one."));
  // Going back to it says so again rather than trying the same file.
  rig.player->Previous();
  CHECK_EQ(rig.player->Current()->id, 1);
  CHECK_EQ(rig.player->Error(), S("“Song 1” wouldn't play from your server."));
  CHECK_EQ(rig.audio.Loads().size(), size_t(2));
}

TEST(player, AStreamThatStopsAnsweringIsTriedAtTheOtherAddress) {
  Rig rig(TwoRoutes());
  rig.server.Add(MakeSong(1));
  rig.server.Add(MakeSong(2));
  rig.player->Play({MakeSong(1), MakeSong(2)}, 0);
  REQUIRE(rig.Loads(1));
  CHECK(rig.Url(0).starts_with(kServer + "/rest/stream?"));
  rig.server.unreachableHosts = {"10.20.30.40"}; // left home mid-song
  rig.audio.onMessage(R"({"ev":"error","code":"library_unreachable"})");
  REQUIRE(rig.Loads(2));
  CHECK(rig.Url(1).starts_with("https://music.example.com/rest/stream?"));
  CHECK(rig.player->Current()->id == 1 && rig.player->Error().empty());
}

TEST(player, LeavingHomeMidSongCarriesOnAtTheAwayAddressFromTheSamePoint) {
  Rig rig(TwoRoutes());
  rig.server.Add(MakeSong(1));
  rig.server.Add(MakeSong(2));
  rig.player->Play({MakeSong(1), MakeSong(2)}, 0);
  REQUIRE(rig.Loads(1));
  rig.audio.onMessage(R"({"ev":"state","state":"playing"})");
  rig.audio.onMessage(R"({"ev":"time","t":42.0,"d":180.0})");
  rig.server.unreachableHosts = {"10.20.30.40"};
  rig.music.NetworkChanged();
  REQUIRE(rig.Loads(2));
  CHECK(rig.Url(1).starts_with("https://music.example.com/rest/stream?"));
  const double resumed = rig.audio.Loads()[1]["t"].Num();
  CHECK(resumed >= 42 && resumed < 45 && rig.audio.Loads()[1]["autoplay"].Bool());
  CHECK(rig.player->Current()->id == 1 && rig.player->Error().empty());
  // The next song comes from the away address too.
  rig.audio.onMessage(R"({"ev":"state","state":"playing"})");
  rig.player->Next();
  REQUIRE(rig.Loads(3));
  CHECK(rig.Url(2).starts_with("https://music.example.com/rest/stream?") && rig.audio.Loads()[2]["t"].IsNull());
}

TEST(player, AStreamThatDiesIsPickedUpWhereItStopped) {
  Rig rig(TwoRoutes());
  rig.server.Add(MakeSong(1));
  rig.player->Play({MakeSong(1)}, 0);
  REQUIRE(rig.Loads(1));
  rig.server.unreachableHosts = {"10.20.30.40"};
  rig.audio.onMessage(R"({"ev":"error","code":"library_unreachable","t":97.5})");
  REQUIRE(rig.Loads(2));
  CHECK_EQ(rig.audio.Loads()[1]["t"].Num(), 97.5);
}

TEST(player, ARefusedLocalNetworkIsExplained) {
  Rig rig;
  rig.server.deniedHosts = {"10.20.30.40"};
  rig.server.Add(MakeSong(1));
  rig.player->Play({MakeSong(1)}, 0);
  CHECK(test::Until([&] { return !rig.player->Error().empty(); }, 2));
  CHECK(rig.player->Error().starts_with("Windows Firewall is keeping som off your network"));
  CHECK(rig.music.LocalNetworkDenied());
  // Allowed again: the next check clears it.
  rig.server.deniedHosts = {};
  rig.music.NetworkChanged();
  CHECK(test::Until([&] { return !rig.music.LocalNetworkDenied(); }, 2));
}

TEST(player, AStreamThatStopsAnsweringIsTriedOnceThenExplained) {
  Rig rig;
  rig.server.Add(MakeSong(1));
  rig.server.Add(MakeSong(2));
  rig.player->Play({MakeSong(1), MakeSong(2)}, 0);
  REQUIRE(rig.Loads(1));
  rig.audio.onMessage(R"({"ev":"error","code":"library_unreachable"})");
  CHECK(test::Until([&] { return !rig.player->Error().empty(); }, 2));
  CHECK(rig.player->Error().starts_with("Couldn't reach your music server"));
  CHECK_EQ(rig.audio.Loads().size(), size_t(1)); // no other address, and lookups wait a minute
  CHECK(rig.player->Current()->id == 1 && !rig.player->ShowPlaying());
}

TEST(player, WithoutAServerNothingPlaysAndNewSettingsLookSongsUpAgain) {
  Rig rig{std::nullopt};
  rig.server.Add(MakeSong(1));
  rig.player->Play({MakeSong(1)}, 0);
  CHECK_EQ(rig.player->Error(), S("Add your music server in Settings to play music."));
  CHECK(rig.server.seen.empty() && rig.audio.Loads().empty());
  rig.music.SetConfig(ServerConfig());
  rig.index->SettingsChanged();
  if (const auto refresh = rig.index->RefreshList()) test::Wait(refresh);
  rig.player->Play({MakeSong(1)}, 0);
  CHECK(rig.Loads(1));
  rig.music.SetConfig(std::nullopt);
  rig.index->SettingsChanged();
  CHECK(rig.index->GetState() == ServerIndex::State::NotSetUp);
  CHECK(!rig.player->IsPlayable(MakeSong(1)));
}

// --- The player's side of ServerIndexTests

TEST(player, GreyedSongsAreLeftOutAndTheRestPlayWithoutSearching) {
  Rig rig;
  rig.server.Add(MakeSong(2));
  rig.server.Add(MakeSong(4));
  rig.Sync();
  rig.player->Play({MakeSong(1), MakeSong(2), MakeSong(3), MakeSong(4)}, 0);
  CHECK_EQ(rig.player->Current()->id, 2);
  CHECK_EQ(QueueOf(*rig.player), (Numbers{4}));
  REQUIRE(rig.Loads(1));
  CHECK(rig.Url(0) == StreamUrl("lib-2") && rig.server.requests.empty());
  // Clicking a greyed song says why, and changes nothing.
  rig.player->PlayOrToggle({MakeSong(1), MakeSong(2)}, 0);
  CHECK_EQ(rig.player->Error(), S("“Song 1” isn't on your server yet."));
  CHECK(rig.player->Current()->id == 2 && rig.audio.Loads().size() == 1);
  rig.player->AddToQueue(MakeSong(3));
  rig.player->PlayNext(MakeSong(3));
  rig.player->AppendAutoplay({MakeSong(1), MakeSong(3)});
  CHECK_EQ(QueueOf(*rig.player), (Numbers{4}));
  // A list with nothing on the server doesn't start.
  rig.player->Play({MakeSong(1), MakeSong(3)}, 0);
  CHECK_EQ(rig.player->Error(), S("None of these songs are on your server yet."));
  CHECK_EQ(rig.player->Current()->id, 2);
}

TEST(player, AServerThatListsNothingIsAskedSongBySong) {
  Rig rig;
  rig.server.listsNothing = true;
  rig.server.Add(MakeSong(1));
  rig.Sync();
  CHECK(rig.index->GetState() == ServerIndex::State::Failed);
  CHECK(rig.index->AvailabilityOf(MakeSong(1)).kind == ServerIndex::Availability::Kind::Unknown);
  rig.player->Play({MakeSong(1)}, 0);
  CHECK(rig.Loads(1));
  CHECK_EQ(rig.server.Queries(), (std::vector<S>{"Song 1 Artist"}));
}

TEST(player, NothingToPlayThroughIsSaidOnceAndTheSongStays) {
  Rig rig;
  rig.server.Add(MakeSong(1));
  rig.server.Add(MakeSong(2));
  rig.player->Play({MakeSong(1), MakeSong(2)}, 0);
  REQUIRE(rig.Loads(1));
  rig.audio.onMessage(R"({"ev":"state","state":"paused"})");
  rig.audio.onMessage(R"({"ev":"error","code":"no_output","t":0})");
  CHECK(rig.player->Error().starts_with("Windows has no speakers"));
  CHECK(rig.player->Current()->id == 1 && rig.player->Loaded() && !rig.player->ShowPlaying());
  rig.player->Toggle(); // plugged in now
  CHECK_EQ(rig.audio.commands.back()["cmd"].Str(), S("play"));
}
