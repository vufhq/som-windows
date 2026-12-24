// Ported from the Mac's RecommenderTests and AutoplayTests, and Autoplay and ForYou with pretend services.
#include "test.h"
#include <cmath>
#include "autoplay.h"
#include "fake_subsonic.h"
#include "files.h"

using namespace som;
using namespace som::recommender;
using namespace fixtures;
using S = std::string;
using Numbers = std::vector<int64_t>;
using Source = Candidate::Source;
using Origin = Player::Origin;
using Outcome = ListenEvent::Outcome;

namespace {

Song Track(int64_t id, int64_t artist = 1, const S& genre = "Rock", const S& title = "") {
  Song s;
  s.id = id;
  s.title = title.empty() ? "Track " + std::to_string(id) : title;
  s.artist = "Artist " + std::to_string(artist);
  s.artistId = artist;
  s.albumId = id;
  s.album = "Album " + std::to_string(id);
  s.genre = genre;
  s.durationMs = 200'000;
  return s;
}
Song Pop(int64_t id, int64_t artist, const S& genre = "Pop", const S& title = "") { return Track(id, artist, genre, title); }
// Track(from) to Track(to), by one artist, or each by its own when `artist` is 0.
std::vector<Song> Tracks(int64_t from, int64_t to, int64_t artist, const S& genre = "Rock") {
  std::vector<Song> out;
  for (int64_t id = from; id <= to; ++id) out.push_back(Track(id, artist ? artist : id, genre));
  return out;
}
std::vector<Candidate> From(Source source, const std::vector<Song>& songs) { std::vector<Candidate> out; AddCandidates(out, songs, source); return out; }
std::vector<Candidate> operator+(std::vector<Candidate> a, const std::vector<Candidate>& b) { a.insert(a.end(), b.begin(), b.end()); return a; }
size_t CountBy(const std::vector<Song>& songs, int64_t artist) { return std::count_if(songs.begin(), songs.end(), [&](const Song& s) { return s.artistId == artist; }); }
bool Has(const std::vector<Song>& songs, int64_t id) { return std::any_of(songs.begin(), songs.end(), [&](const Song& s) { return s.id == id; }); }
bool Near(double a, double b) { return std::abs(a - b) < 1e-9; }
Player::Played Played(const Song& song, double listened, bool finished = false, Origin origin = Origin::Chosen) { return {song, origin, listened, 200, finished}; }

struct Host : PlayerHost {
  std::function<void(const S&)> onMessage;
  std::vector<json::Value> loads;
  void Attach(std::function<void(const S&)> fn) override { onMessage = std::move(fn); }
  void Send(const S& text) override { const json::Value c = json::Value::Parse(text); if (c["cmd"].Str() == "load") loads.push_back(c); }
  void Emit(const S& text) { onMessage(text); }
  void Playing() { Emit(R"({"ev":"state","state":"playing"})"); }
  void Ended() { Emit(R"({"ev":"state","state":"ended"})"); }
};

// A player whose host is ready and whose music server has the tracks given.
struct Rig {
  FakeServer server;
  Host host;
  MusicServer music{server.Fetch()};
  std::unique_ptr<ServerIndex> index;
  std::unique_ptr<Player> player;
  int asks = 0;
  explicit Rig(const std::vector<Song>& onServer = Tracks(1, 9, 1), bool listed = false) {
    for (const Song& s : onServer) {
      server.Add(s);
      server.entries.back().genre = s.genre;
    }
    music.SetConfig(ServerConfig());
    index = std::make_unique<ServerIndex>(music);
    if (listed) test::Wait(index->RefreshList(ServerIndex::Refresh::Full));
    player = std::make_unique<Player>(index.get());
    player->Attach(&host);
    host.Emit(R"({"ev":"ready"})");
    player->onRunningLow = [this] { ++asks; };
  }
  Player* operator->() { return player.get(); }
  Numbers Queue() const { Numbers out; for (const auto& item : player->Queue()) out.push_back(item.song.id); return out; }
  std::vector<Origin> Origins() const { std::vector<Origin> out; for (const auto& item : player->Queue()) out.push_back(item.origin); return out; }
  bool Loads(size_t count) { return test::Until([&] { return host.loads.size() == count; }, 2); }
};

} // namespace

// --- RecommenderTests

TEST(recommender, WithNoHistoryTheChartLeads) { CHECK_EQ(Ids(Rank(From(Source::Chart, Tracks(1, 6, 0)), Taste(), 4)), (Numbers{1, 2, 3, 4})); }

TEST(recommender, TasteWeighsLikesOverPlaylistsOverRecentPlays) {
  const Taste taste = TasteOf({Pop(1, 10)}, {Pop(2, 30), Pop(3, 30, "Rock")}, {Pop(4, 20, "Rock")});
  CHECK_EQ(TopArtists(taste, 3), (Numbers{10, 20, 30}));
  CHECK(taste.known == (std::set<int64_t>{1, 2, 3, 4}));
  // Pop: a like (3) and the latest play (1). Rock: a playlist entry (2) and an older play (0.93).
  CHECK_EQ(TopGenres(taste, 2), (std::vector<S>{"Pop", "Rock"}));
  CHECK(Near(taste.genres.at("Pop"), 4) && Near(taste.genres.at("Rock"), 2.93));
}

TEST(recommender, NeverRepeatsTheLibraryOrAnEditionOfIt) {
  const Song liked = Pop(1, 10, "Pop", "Glow"), clean = Pop(2, 10, "Pop", "Glow (feat. Someone)"), fresh = Pop(3, 10, "Pop", "Other");
  CHECK_EQ(Ids(Rank(From(Source::Artist, {liked, clean, fresh}), TasteOf({liked}, {}, {}), 10)), (Numbers{3}));
}

TEST(recommender, FavouriteArtistsRankFirstButNeverCrowdTheList) {
  const Taste taste = TasteOf({Pop(1, 10), Pop(2, 10)}, {}, {});
  const auto picks = Rank(From(Source::Artist, Tracks(100, 105, 10, "Pop")) + From(Source::Genre, Tracks(200, 205, 0, "Pop")), taste, 6);
  REQUIRE(picks.size() == 6);
  CHECK_EQ(picks[0].artistId, int64_t(10));
  CHECK_EQ(CountBy(picks, 10), size_t(kPerArtist));
  CHECK(picks[2].artistId != 10 && picks[5].artistId != 10); // every third pick is someone new
}

TEST(recommender, ServerSongsCountForTheArtistTheListenerLikes) {
  // Liked from the catalog as artist 10; the server knows the same artist by its own ID.
  const Taste taste = TasteOf({Pop(1, 10)}, {}, {});
  const int64_t server = server_id::Artist("ar-1");
  std::vector<Song> onServer;
  for (int64_t id = 100; id <= 103; ++id) onServer.push_back(Pop(-id, server, "Jazz"));
  const auto others = From(Source::Genre, Tracks(200, 203, 0, "Pop")); // the genre the listener likes
  std::vector<Candidate> linked;
  AddCandidates(linked, onServer, Source::Artist, 10);
  const auto picks = Rank(linked + others, taste, 6);
  REQUIRE(!picks.empty());
  CHECK_EQ(picks[0].artistId, server);
  CHECK_EQ(CountBy(picks, server), size_t(kPerArtist)); // they still count as that artist, so they don't crowd the list
  // Without that, they'd be strangers, behind songs that only share the listener's genre.
  CHECK(Rank(From(Source::Artist, onServer) + others, taste, 6)[0].artistId != server);
}

TEST(recommender, ADuplicateCandidateKeepsItsBestScore) {
  const Song shared = Pop(5, 10);
  const std::vector<Candidate> list = {{shared, Source::Chart, 9, 10}, {shared, Source::Artist, 0, 10}, {Pop(6, 99, "Jazz"), Source::Chart, 0, 10}};
  CHECK_EQ(Ids(Rank(list, TasteOf({Pop(1, 10)}, {}, {}), 5)), (Numbers{5, 6}));
}

// --- AutoplayQueueTests

TEST(autoplay, StartingOneOfTheLastSongsAsksForMore) {
  Rig p;
  p->Play(Tracks(1, 5, 1), 0);
  p.host.Playing();
  CHECK_EQ(p.asks, 0);
  p->JumpAhead(2); // two songs left after this one
  p.host.Playing();
  CHECK_EQ(p.asks, 1);
  p->RemoveQueued(p->Queue()[0].id); // removing a queued song brings the end closer too
  CHECK_EQ(p.asks, 2);
}

TEST(autoplay, RepeatNeverAsksForMore) {
  Rig p;
  p->CycleRepeat(); // all
  p->Play({Track(1)}, 0);
  p.host.Playing();
  CHECK_EQ(p.asks, 0);
}

TEST(autoplay, ItsSongsQueueAfterTheListenersAndAreMarked) {
  Rig p;
  p->Play({Track(1), Track(2)}, 0);
  const int generation = p->ListGeneration();
  p->AppendAutoplay({Track(3), Track(4)});
  CHECK_EQ(p.Queue(), (Numbers{2, 3, 4}));
  CHECK(p.Origins() == (std::vector<Origin>{Origin::Chosen, Origin::Autoplay, Origin::Autoplay}));
  CHECK_EQ(Ids(p->ChosenSongs()), (Numbers{1, 2}));
  p->AddToQueue(Track(5)); // what the listener queues plays before autoplay's songs
  CHECK_EQ(p.Queue(), (Numbers{2, 5, 3, 4}));
  p->RemoveQueuedAutoplay([](const Song& s) { return s.id == 3; });
  CHECK_EQ(p.Queue(), (Numbers{2, 5, 4}));
  p->RemoveQueuedAutoplay();
  CHECK_EQ(p.Queue(), (Numbers{2, 5}));
  p->Play({Track(9)}, 0);
  CHECK_EQ(p->ListGeneration(), generation + 1);
}

TEST(autoplay, AQueueThatRanOutCarriesOnWithItsFirstSong) {
  Rig p;
  p->Play({Track(1)}, 0);
  REQUIRE(p.Loads(1));
  p.host.Playing();
  CHECK_EQ(p.asks, 1); // the last song started
  p.host.Ended();
  CHECK_EQ(p.asks, 2); // and ended with nothing after it: ask again
  CHECK_EQ(p->Current()->id, int64_t(1));
  p->AppendAutoplay({Track(2), Track(3)});
  CHECK_EQ(p->Current()->id, int64_t(2));
  CHECK(p->CurrentOrigin() == Origin::Autoplay);
  REQUIRE(p.Loads(2));
  CHECK_EQ(p.host.loads.back()["url"].Str(), StreamUrl("lib-2"));
  CHECK(p.host.loads.back()["autoplay"].Bool());
}

TEST(autoplay, SongsAddedBeforeTheEndDontInterruptTheOnePlaying) {
  Rig p;
  p->Play({Track(1)}, 0);
  REQUIRE(p.Loads(1));
  p.host.Playing();
  p->AppendAutoplay({Track(2)});
  CHECK_EQ(p->Current()->id, int64_t(1));
  CHECK_EQ(p.Queue(), (Numbers{2}));
}

TEST(autoplay, LeavingASongReportsHowMuchOfItWasHeard) {
  Rig p;
  std::vector<Player::Played> reports;
  p->onSongLeft = [&](const Player::Played& played) { reports.push_back(played); };
  p->Play(Tracks(1, 3, 1), 0);
  p.host.Playing();
  p.host.Emit(R"({"ev":"time","t":12,"d":200})");
  p->Next();
  REQUIRE(reports.size() == 1);
  CHECK(reports[0].song.id == 1 && reports[0].origin == Origin::Chosen && !reports[0].finished);
  CHECK(reports[0].listened >= 12 && reports[0].listened < 13);
  p.host.Playing();
  p.host.Ended();
  REQUIRE(reports.size() == 2);
  CHECK(reports[1].song.id == 2 && reports[1].finished);
  p->Next(); // a song that never started isn't reported
  CHECK_EQ(reports.size(), size_t(2));
}

// --- ListeningLogTests

TEST(listening, OutcomesFollowTheThirtySecondAndEightyPercentRules) {
  CHECK(ListeningLog::OutcomeOf(10, 200, false) == Outcome::Skipped);
  CHECK(ListeningLog::OutcomeOf(45, 200, false) == Outcome::Partial);
  CHECK(ListeningLog::OutcomeOf(160, 200, false) == Outcome::Completed);
  CHECK(ListeningLog::OutcomeOf(5, 200, true) == Outcome::Completed);
  CHECK(ListeningLog::OutcomeOf(20, 22, false) == Outcome::Completed); // a very short song heard almost to the end isn't a skip
}

TEST(listening, TheLogSurvivesARelaunchAndKeepsItsLimit) {
  const std::wstring file = test::NewProfile() + L"\\listening.json";
  ListeningLog first(file);
  first.Record(Played(Track(1), 10));
  first.Record(Played(Track(2), 200, true, Origin::Autoplay));
  const ListeningLog second(file);
  CHECK(second.Events() == first.Events());
  REQUIRE(second.Events().size() == 2);
  CHECK(second.Events()[0].outcome == Outcome::Skipped && second.Events()[1].outcome == Outcome::Completed);
  CHECK(second.Events()[0].origin == Origin::Chosen && second.Events()[1].origin == Origin::Autoplay);
  CHECK_EQ(second.RecentSongIds(5), (Numbers{2, 1}));

  ListeningLog memory;
  for (size_t id = 1; id <= ListeningLog::kLimit + 5; ++id) memory.Record(Played(Track((int64_t)id), 60));
  CHECK_EQ(memory.Events().size(), ListeningLog::kLimit);
  CHECK_EQ(memory.Events().front().songId, int64_t(6));
}

TEST(listening, TheFileIsTheMacs) {
  const std::wstring folder = test::NewProfile(), file = folder + L"\\listening.json", hidden = folder + L"\\hidden.json";
  // Written by JSONEncoder with dates in seconds since 1970; a server song's ID needs all 64 bits.
  files::Write(file, R"({"events":[{"at":1766500000.25,"origin":"chosen","songId":-9007199254740993,"genre":"J-Pop","outcome":"partial","artistId":-5,"listened":61.5},{"songId":2,"outcome":"loved"}],"version":1})");
  ListeningLog log(file, [] { return 1766500100.0; });
  REQUIRE(log.Events().size() == 1); // one damaged event is skipped
  CHECK(log.Events()[0] == (ListenEvent{-9007199254740993, -5, "J-Pop", 1766500000.25, 61.5, Outcome::Partial, Origin::Chosen}));
  log.Record(Played(Track(3, 4), 5));
  const json::Value saved = json::Value::Parse(files::Read(file).value_or(""));
  CHECK_EQ(saved["version"].Int(), int64_t(1));
  CHECK_EQ(json::Write(saved["events"].Items().at(1), {false, true}), S(R"({"artistId":4,"at":1766500100,"genre":"Rock","listened":5,"origin":"chosen","outcome":"skipped","songId":3})"));

  files::Write(hidden, R"({"version":1,"songs":[{"id":7,"name":"Glow · Someone"}],"artists":[{"name":"Artist 9","id":-9}]})");
  Blocklist list(hidden);
  CHECK(list.Blocks(Track(7, 1)) && list.Blocks(Track(1, -9)) && !list.Blocks(Track(1, 2)));
  list.HideSong(Track(8, 2));
  CHECK_EQ(json::Write(json::Value::Parse(files::Read(hidden).value_or("")), {false, true}),
           S(R"({"artists":[{"id":-9,"name":"Artist 9"}],"songs":[{"id":7,"name":"Glow · Someone"},{"id":8,"name":"Track 8 · Artist 2"}],"version":1})"));
}

TEST(listening, SessionsSplitAfterHalfAnHourApart) {
  double time = 0;
  ListeningLog log({}, [&] { return time; });
  log.Record(Played(Track(1), 60));
  time += 10 * 60;
  log.Record(Played(Track(2), 60));
  time += 40 * 60;
  log.Record(Played(Track(3), 60));
  const auto sessions = ListeningLog::Sessions(log.Events());
  REQUIRE(sessions.size() == 2 && sessions[0].size() == 2 && sessions[1].size() == 1);
  CHECK(sessions[0][0].songId == 1 && sessions[0][1].songId == 2 && sessions[1][0].songId == 3);
}

TEST(listening, SignalsKeepAutoplaysPicksApart) {
  ListeningLog log;
  log.Record(Played(Track(1, 10), 200, true));                   // chosen, heard out
  log.Record(Played(Track(2, 20), 200, true, Origin::Autoplay)); // autoplay only
  log.Record(Played(Track(3, 30), 8));                           // skipped
  log.Record(Played(Track(4, 40), 90));                          // chosen, partly
  log.Record(Played(Track(5, 50), 90, false, Origin::Autoplay));
  log.Record(Played(Track(5, 50), 90));                          // later chosen too
  const Signals signals = SignalsFrom(log.Events());
  CHECK(signals.autoplayOnly == (std::set<int64_t>{2}));
  CHECK(signals.completionsByArtist == (std::map<int64_t, int>{{10, 1}}));
  CHECK(signals.skipsBySong == (std::map<int64_t, int>{{3, 1}}));
  CHECK(signals.skipsByArtist == (std::map<int64_t, int>{{30, 1}}));
  CHECK(signals.sessionArtists == (std::vector<Numbers>{{10, 40, 50}})); // only what the listener chose and didn't skip
}

TEST(listening, NotInterestedSurvivesARelaunchAndCanBeUndone) {
  const std::wstring file = test::NewProfile() + L"\\hidden.json";
  Blocklist first(file);
  first.HideSong(Track(1, 10));
  first.HideArtistOf(Track(2, 20));
  Blocklist second(file);
  CHECK(second.Blocks(Track(1, 10)) && second.Blocks(Track(3, 20)) && !second.Blocks(Track(4, 30)));
  second.UnhideArtist(20);
  CHECK(!second.Blocks(Track(3, 20)));
  CHECK(second.SongIds() == (std::set<int64_t>{1}));
}

TEST(listening, TheBlocklistKeepsItsIDsInStepThroughEditsAndReloads) {
  const std::wstring file = test::NewProfile() + L"\\hidden.json";
  const Song hidden = Track(1, 7), byArtist = Track(2, 7);
  Blocklist blocklist(file);
  blocklist.HideSong(hidden);
  blocklist.HideSong(hidden);
  blocklist.HideArtistOf(hidden);
  CHECK_EQ(blocklist.Songs().size(), 1u);
  CHECK(blocklist.SongIds() == (std::set<int64_t>{1}) && blocklist.ArtistIds() == (std::set<int64_t>{7}));
  CHECK(blocklist.Blocks(hidden) && blocklist.Blocks(byArtist));
  Blocklist restored(file);
  CHECK(restored.SongIds() == (std::set<int64_t>{1}) && restored.ArtistIds() == (std::set<int64_t>{7}));
  CHECK(restored.Blocks(byArtist));
  restored.UnhideArtist(7);
  CHECK(restored.ArtistIds().empty() && !restored.Blocks(byArtist) && restored.Blocks(hidden));
  restored.Clear();
  CHECK(restored.SongIds().empty() && !restored.Blocks(hidden));
}

// --- ContinuationTests

TEST(recommender, TasteCountsAutoplayLessAndSkipsAgainst) {
  Signals signals;
  signals.autoplayOnly = {1};
  signals.skipsByArtist = {{20, 1}};
  signals.completionsByArtist = {{30, 2}};
  const Taste taste = TasteOf({}, {Track(1, 10), Track(2, 20)}, {}, signals);
  CHECK(Near(taste.artists.at(10), 0.25) && Near(taste.artists.at(20), 0.93 - 0.6) && Near(taste.artists.at(30), 0.8));
  signals.skipsByArtist = {{20, 3}}; // an artist the listener mostly skips is never a "top artist"
  const auto top = TopArtists(TasteOf({}, {Track(2, 20)}, {}, signals), 5);
  CHECK(std::find(top.begin(), top.end(), 20) == top.end());
}

TEST(recommender, NeighboursComeFromSharedPlaylistsAndSessions) {
  const auto near = ArtistNeighbors({1}, {{1, 2, 3}, {1, 2}, {4, 5}, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, {1}});
  CHECK(!near.contains(1));
  CHECK_EQ(near.at(2), 1.0);
  CHECK(near.at(3) > near.at(4));
  CHECK_EQ(near.at(4), near.at(10)); // only met in the one big playlist
  CHECK(ArtistNeighbors({99}, {{1, 2}}).empty());
}

TEST(recommender, ABatchFollowsTheSeedsAndSpreadsArtistsOut) {
  Continuation input;
  input.seeds = {Track(1, 1), Track(2, 1)};
  input.candidates = From(Source::Artist, Tracks(101, 105, 1)) + From(Source::Artist, Tracks(201, 203, 2, "Indie")) +
                     From(Source::Genre, {Track(301, 3), Track(401, 4), Track(501, 5)}) + From(Source::Genre, {Track(601, 6, "Pop")});
  input.neighbors = {{2, 1}};
  input.lastArtist = 1;
  const auto batch = Continue(input, 10);
  REQUIRE(!batch.empty());
  CHECK(batch[0].artistId != 1); // the album just ended on artist 1
  for (size_t i = 1; i < batch.size(); ++i) CHECK(batch[i].artistId != batch[i - 1].artistId);
  CHECK_EQ(CountBy(batch, 1), size_t(continuation::kPerArtist));
  CHECK(CountBy(batch, 2) > 0);              // a neighbour, though another genre
  CHECK(!Has(batch, 601));                   // unrelated to the seeds
  CHECK(!Has(batch, 1) && !Has(batch, 2));   // never the seeds themselves
}

TEST(recommender, ABatchLeavesOutWhatWasJustPlayedQueuedHiddenOrSkipped) {
  Continuation input;
  input.seeds = {Track(1, 1)};
  auto songs = Tracks(101, 106, 1);
  songs.push_back(Track(201, 2));
  songs.push_back(Track(301, 3));
  input.candidates = From(Source::Artist, songs);
  input.signals.skipsBySong = {{103, 2}};
  input.neighbors = {{2, 1}, {3, 0.5}};
  input.exclude = {101};
  input.hiddenSongs = {102};
  input.hiddenArtists = {2};
  const auto batch = Continue(input, 10);
  CHECK(!Has(batch, 101) && !Has(batch, 102) && !Has(batch, 103) && !Has(batch, 201));
  CHECK(Has(batch, 301));
}

TEST(recommender, ABatchMixesInSongsTheListenerAlreadyLikes) {
  const Song liked = Track(701, 7); // same genre as the seed
  Continuation input;
  input.seeds = {Track(1, 1)};
  input.candidates = From(Source::Artist, Tracks(101, 104, 1)) + From(Source::Genre, Tracks(301, 306, 0));
  input.familiar = {liked};
  input.taste = TasteOf({liked}, {}, {});
  const auto batch = Continue(input, 6);
  REQUIRE(batch.size() >= 3);
  CHECK(Has({batch.begin(), batch.begin() + 3}, 701));
  CHECK(batch[1].id >= 301 && batch[1].id <= 306); // a new artist in the second slot
}

TEST(recommender, ANewListenerStillGetsSongsFromTheSeedsAlone) {
  Continuation input;
  input.seeds = {Track(1, 1)};
  input.candidates = From(Source::Artist, Tracks(101, 103, 1)) + From(Source::Genre, Tracks(301, 303, 0));
  const auto batch = Continue(input, 5);
  REQUIRE(batch.size() == 5);
  CHECK_EQ(batch[0].artistId, int64_t(1));
}

TEST(recommender, TheFallbackShufflesLikedSongsThenUsesTheChart) {
  const std::vector<Song> liked = {Track(1, 1), Track(2, 1), Track(3, 2), Track(4, 3), Track(5, 4)}, chart = {Track(8, 8), Track(9, 9)};
  // Artists spread out, the excluded and hidden songs left out, the chart after liked songs.
  CHECK_EQ(Ids(Fallback(liked, chart, {4}, {5}, {}, 0, 5, [](auto&) {})), (Numbers{1, 3, 2, 8, 9}));
  CHECK(Fallback({}, {}, {}, {}, {}, 0, 5).empty());
}

// --- Autoplay and For you, with everything they ask pretend

namespace {

S SongJson(const Song& s) {
  json::Value v = SongValue(s);
  return json::Write(v.Set("wrapperType", "track").Set("kind", "song").Set("trackId", s.id).Set("trackName", s.title).Set("artistName", s.artist).Set("artistId", s.artistId)
                         .Set("collectionId", s.albumId).Set("collectionName", s.album).Set("primaryGenreName", s.genre).Set("trackTimeMillis", s.durationMs));
}
S Results(const std::vector<Song>& songs) {
  S items;
  for (const Song& s : songs) items += (items.empty() ? "" : ",") + SongJson(s);
  return "{\"results\":[" + items + "]}";
}

struct Whole {
  Rig rig;
  FakeWeb web;
  std::wstring folder = test::NewProfile();
  MusicLibrary library{folder + L"\\library.json"};
  Catalog catalog{web.Fetch(), "US"};
  PlaylistStore playlists;
  ListeningLog log;
  Blocklist blocklist;
  Autoplay::Sources sources{*rig.player, catalog, library, playlists, log, blocklist, *rig.index};
  explicit Whole(const std::vector<Song>& onServer) : rig(onServer, true) {}
};

} // namespace

TEST(autoplay, ABatchComesFromTheServerAndTheCatalogButOnlyWhatTheServerHas) {
  Whole w(Tracks(1, 20, 1));
  Autoplay autoplay(w.sources, true);
  w.rig->onRunningLow = [&] { autoplay.Refill(); };
  w.rig->Play({Track(1)}, 0);
  w.rig.host.Playing();
  CHECK(autoplay.Fetching());
  REQUIRE(test::Until([&] { return w.web.Find("lookup?id=1&") == 0; }));
  auto popular = Tracks(1, 5, 1);
  popular.push_back(Track(77, 1)); // not on the server
  w.web.Reply(0, 200, Results(popular));
  // Then the seed's genre's chart, which doesn't answer usefully.
  REQUIRE(test::Until([&] { return w.web.asked.size() == 2; }));
  w.web.Reply(1, 500);
  REQUIRE(test::Until([&] { return !autoplay.Fetching(); }));
  const auto queue = w.rig.Queue();
  CHECK(!queue.empty());
  for (const int64_t id : queue) CHECK(id != 1 && id != 77);
  for (const Origin origin : w.rig.Origins()) CHECK(origin == Origin::Autoplay);
}

TEST(autoplay, WhenTheCatalogIsSlowLikedSongsKeepTheMusicGoing) {
  Whole w({Track(1, 1), Track(2, 2), Track(3, 3), Track(4, 4)});
  for (const int64_t id : {2, 3, 4, 5}) w.library.ToggleLike(Track(id, id, "Jazz")); // 5 isn't on the server
  w.log.Record(Played(Track(2, 2), 200, true));                                       // just heard
  Autoplay autoplay(w.sources, true, 0.1);
  w.rig->Play({Track(1)}, 0);
  autoplay.Refill();
  REQUIRE(test::Until([&] { return !autoplay.Fetching(); }));
  auto queue = w.rig.Queue();
  std::sort(queue.begin(), queue.end());
  CHECK_EQ(queue, (Numbers{3, 4}));
}

TEST(autoplay, TurnedOffItStopsAndTakesItsSongsAway) {
  Whole w(Tracks(1, 9, 1));
  Autoplay autoplay(w.sources, true, 0.1);
  w.rig->Play({Track(1), Track(2)}, 0);
  w.rig->AppendAutoplay({Track(3)});
  autoplay.Refill();
  CHECK(autoplay.Fetching());
  autoplay.SetEnabled(false);
  CHECK(!autoplay.Fetching());
  CHECK_EQ(w.rig.Queue(), (Numbers{2}));
  test::Wait(async::Sleep(0.3)); // the answer that was on its way is dropped
  CHECK_EQ(w.rig.Queue(), (Numbers{2}));
  autoplay.Refill();
  CHECK(!autoplay.Fetching());
}

TEST(autoplay, SongsPickedForAnOldListAreThrownAway) {
  Whole w(Tracks(1, 30, 0));
  Autoplay autoplay(w.sources, true, 0.1);
  w.rig->Play({Track(1, 1)}, 0);
  autoplay.Refill();
  test::Settle();
  w.rig->Play({Track(2, 2), Track(3, 3), Track(4, 4), Track(5, 5)}, 0); // plenty queued now
  REQUIRE(test::Until([&] { return !autoplay.Fetching(); }));
  CHECK_EQ(w.rig.Queue(), (Numbers{3, 4, 5}));
}

TEST(for_you, PicksComeFromFavouritesOnTheServer) {
  std::vector<Song> onServer = Tracks(1, 8, 1);
  for (const Song& s : Tracks(20, 25, 0)) onServer.push_back(s);
  Whole w(onServer);
  w.library.ToggleLike(Track(1, 1));
  w.blocklist.HideSong(Track(21, 21));
  ForYou forYou(w.sources);
  CHECK(forYou.GetState() == Load::Idle);
  forYou.RefreshIfNeeded();
  test::Settle();
  CHECK(forYou.GetState() == Load::Loading);
  // The charts, the artist's popular songs, then the genre's chart.
  const int songs = w.web.Find("songs.json"), albums = w.web.Find("albums.json");
  REQUIRE(songs >= 0 && albums >= 0);
  w.web.Reply(songs, 200, R"({"feed":{"results":[{"id":"20"},{"id":"21"},{"id":"99"}]}})");
  w.web.Reply(albums, 200, R"({"feed":{"results":[]}})");
  REQUIRE(test::Until([&] { return w.web.Find("lookup?id=20,21,99") >= 0; }));
  w.web.Reply(w.web.Find("lookup?id=20,21,99"), 200, Results({Track(20, 20), Track(21, 21), Track(99, 99)}));
  REQUIRE(w.web.Find("lookup?id=1&") >= 0);
  w.web.Reply(w.web.Find("lookup?id=1&"), 200, Results(Tracks(1, 6, 1)));
  REQUIRE(test::Until([&] { return w.web.asked.size() == 5; }));
  w.web.Reply(4, 500);
  REQUIRE(test::Until([&] { return forYou.GetState() == Load::Ready; }));
  const auto& picks = forYou.Songs();
  CHECK(!Has(picks, 1) && !Has(picks, 21) && !Has(picks, 99)); // liked, hidden, not on the server
  CHECK(Has(picks, 20));
  CHECK_EQ(CountBy(picks, 1) + std::count_if(picks.begin(), picks.end(), [](const Song& s) { return server_id::IsServer(s.id); }), size_t(kPerArtist));
  // Nothing has changed since but the chart arriving, so it builds once more and then rests.
  const size_t asked = w.web.asked.size();
  forYou.RefreshIfNeeded();
  test::Settle();
  forYou.RefreshIfNeeded();
  test::Settle();
  CHECK_EQ(w.web.asked.size(), asked + 1);
}

TEST(for_you, OfflineWithNothingToGoOnItFails) {
  Whole w({});
  ForYou forYou(w.sources);
  forYou.RefreshIfNeeded();
  test::Settle();
  w.web.Reply(0, 0);
  w.web.Reply(1, 0);
  test::Settle();
  forYou.RefreshIfNeeded(true);
  test::Settle();
  CHECK(forYou.GetState() == Load::Failed);
}
