#include "test.h"
#include <windows.h>
#include "fake_subsonic.h"
#include "files.h"
#include "random.h"
#include "server_index.h"

using namespace som;
using namespace fixtures;
using S = std::string;
using M = MusicServer;
using Entry = M::Entry;
using A = ServerIndex::Availability;
using State = ServerIndex::State;
using Names = std::vector<S>;
using Numbers = std::vector<int64_t>;

namespace {

struct Rig {
  FakeServer server;
  double now = 1000;
  M music{server.Fetch(), [this] { return now; }};
  std::unique_ptr<ServerIndex> index;
  explicit Rig(bool configured = true) {
    if (configured) music.SetConfig(ServerConfig());
    index = std::make_unique<ServerIndex>(music);
  }
  void Sync() { test::Wait(index->RefreshList(ServerIndex::Refresh::Full)); }
};

A Available(const S& id) { return {A::Kind::Available, id}; }
Names Titles(const ServerIndex::AlbumList& list) { Names out; for (const auto* a : list) out.push_back(a->title); return out; }
template <class T> Names NamesOf(const std::vector<T>& list) {
  Names out;
  for (const T& item : list) {
    if constexpr (requires { item.title; }) out.push_back(item.title);
    else if constexpr (requires { item.Name(); }) out.push_back(item.Name());
    else out.push_back(item.name);
  }
  return out;
}

} // namespace

TEST(server_index, TheWholeListIsFetchedAPageAtATime) {
  Rig rig;
  for (int id = 1; id <= 1234; ++id) rig.server.Add(MakeSong(id));
  CHECK(rig.index->AvailabilityOf(MakeSong(1)).kind == A::Kind::Unknown);
  rig.Sync();
  CHECK_EQ(rig.index->Count().value_or(0), 1234);
  CHECK(rig.index->GetState() == State::Idle);
  Names offsets;
  for (const Asked& a : rig.server.listings) {
    offsets.push_back(a.Query("songOffset"));
    CHECK(a.url.find("&query=%22%22&") != S::npos && a.Query("songCount") == "500" && a.Query("artistCount") == "0" && a.Query("albumCount") == "0");
  }
  CHECK_EQ(offsets, (Names{"0", "500", "1000"}));
  CHECK(rig.index->AvailabilityOf(MakeSong(7)) == Available("lib-7"));
  CHECK(rig.index->AvailabilityOf(MakeSong(5000)).kind == A::Kind::Missing);
  CHECK(rig.server.requests.empty()); // no song was searched for
}

TEST(server_index, TheListIsKeptForNextTimeAndFetchedAgainOnlyWhenTheServerRescans) {
  test::NewProfile();
  const std::wstring file = ServerIndex::DefaultPath();
  FakeServer server;
  server.Add(MakeSong(1));
  double date = 1'800'000'000;
  const auto clock = [&] { return date; };
  M music(server.Fetch());
  music.SetConfig(M::Configuration::Make(kServer, kAway, kKey, M::AccessToken::Make("id.access", "s3cret-token")));
  ServerIndex first(music, file, clock);
  CHECK(!first.RefreshList()); // not before reading what was kept from last time
  test::Wait(first.LoadSaved());
  test::Wait(first.RefreshList());
  test::Wait(first.Flush());
  const S saved = files::Read(file).value_or("");
  CHECK(saved.find("lib-1") != S::npos);
  for (const S secret : {kKey, kEncodedKey, S("10.20.30.40"), S("music.example.com"), S("apiKey"), S("id.access"), S("s3cret-token")})
    CHECK(saved.find(secret) == S::npos);
  CHECK_EQ(json::Value::Parse(saved)["syncedAt"].Num(), 1'800'000'000 - 978'307'200.0); // as Swift counts a date

  // Next launch: the saved list answers straight away, and isn't fetched again so soon.
  const size_t listed = server.listings.size();
  ServerIndex next(music, file, clock);
  test::Wait(next.LoadSaved());
  CHECK(next.AvailabilityOf(MakeSong(1)) == Available("lib-1"));
  CHECK(!next.RefreshList());
  CHECK_EQ(server.scanChecks, 1);
  // A while later, a server that hasn't rescanned isn't asked for the list again…
  date += 16 * 60;
  test::Wait(next.RefreshList());
  CHECK(server.scanChecks == 2 && server.listings.size() == listed);
  // …until it has.
  server.Add(MakeSong(2));
  server.lastScan = "2026-12-11T09:00:00Z";
  date += 16 * 60;
  test::Wait(next.RefreshList());
  CHECK_EQ(server.listings.size(), listed + 1);
  CHECK(next.AvailabilityOf(MakeSong(2)) == Available("lib-2"));
  // Asking for a refresh looks at once, but fetches the list only if the server has rescanned.
  test::Wait(next.RefreshList(ServerIndex::Refresh::Check));
  CHECK(server.scanChecks == 4 && server.listings.size() == listed + 1);
}

TEST(server_index, NewSettingsFetchTheListAgainAndNoServerMeansNothingIsKept) {
  test::NewProfile();
  const std::wstring file = ServerIndex::DefaultPath();
  FakeServer server;
  server.Add(MakeSong(1));
  M music(server.Fetch());
  music.SetConfig(ServerConfig());
  ServerIndex index(music, file);
  test::Wait(index.LoadSaved());
  test::Wait(index.RefreshList());
  test::Wait(index.Flush());
  CHECK(files::Read(file).has_value());
  const size_t listed = server.listings.size();
  music.SetConfig(ServerConfig(kServer, "another"));
  index.SettingsChanged();
  CHECK(index.AvailabilityOf(MakeSong(1)) == Available("lib-1")); // the old list until the new one arrives
  test::Wait(index.RefreshList());
  CHECK_EQ(server.listings.size(), listed + 1);
  music.SetConfig(std::nullopt);
  index.SettingsChanged();
  CHECK(index.GetState() == State::NotSetUp && !index.Count());
  CHECK(index.AvailabilityOf(MakeSong(1)).kind == A::Kind::Missing);
  test::Wait(index.Flush());
  CHECK(!files::Read(file));
}

TEST(server_index, AnAlbumCountsWhenAnyOfItsSongsIsOnTheServer) {
  Entry duet = MakeEntry("c", "Duet", "Guest", "Shared");
  duet.albumArtists = {{std::nullopt, "Host"}};
  const ServerSongs index({MakeEntry("a", "Track", "Queen", "A Night at the Opera (2011 Remaster)"), MakeEntry("b", "Hit", "Someone", "Now 100"), duet,
                           MakeEntry("d", "Radio Song", "Queen", "Greatest Hits"), MakeEntry("e", "Solo", "Queen", "Solo")});
  const auto has = [&](const S& title, const S& artist) { return index.HasSongsFrom(CatalogAlbum(title, artist)); };
  CHECK(has("A Night at the Opera (Deluxe Edition)", "Queen"));
  CHECK(has("A Night At The Opera", "Queen & Friends"));
  CHECK(!has("A Night at the Opera", "Queensryche"));
  CHECK(!has("News of the World", "Queen"));
  CHECK(has("Now 100", "Various Artists"));
  CHECK(!has("Now 100", "Somebody Else"));
  CHECK(has("Shared", "Host"));
  CHECK(has("Solo - Single", "Queen"));
  CHECK(has("Radio Song - Single", "Queen"));
  CHECK(!has("Radio Song - EP", "Queen"));
  CHECK(!has("Radio Song - Single", "Someone"));
}

TEST(server_index, ListsKeepOnlyWhatIsOnTheServer) {
  Rig rig;
  rig.server.Add(MakeSong(2));
  rig.server.Add(MakeSong(4));
  const std::vector<Song> songs = {MakeSong(1), MakeSong(2), MakeSong(3), MakeSong(4)};
  const std::vector<Album> albums = {CatalogAlbum("Album 2", "Artist", 2), CatalogAlbum("Album 3", "Artist", 3)};
  CHECK_EQ(Ids(rig.index->OnServer(songs)), (Numbers{1, 2, 3, 4})); // until the list has loaded, nothing is left out
  CHECK_EQ(Ids(rig.index->OnServer(albums)), (Numbers{2, 3}));
  rig.Sync();
  CHECK_EQ(Ids(rig.index->OnServer(songs)), (Numbers{2, 4}));
  CHECK_EQ(Ids(rig.index->OnServer(albums)), (Numbers{2}));
  rig.server.Add(MakeSong(3));
  rig.Sync();
  CHECK_EQ(Ids(rig.index->OnServer(songs)), (Numbers{2, 3, 4}));
  CHECK_EQ(Ids(rig.index->OnServer(albums)), (Numbers{2, 3}));
  const Rig bare(false);
  CHECK(bare.index->OnServer(songs).empty() && bare.index->OnServer(albums).empty());
}

TEST(server_index, GenresAndDecadesComeFromTheServersTags) {
  const auto tagged = [](const S& id, const S& album, std::optional<S> genre, std::optional<int> year) {
    Entry e = MakeEntry(id, "Song " + id, "Band", album, 200);
    e.albumId = "al-" + album; e.genre = genre; e.year = year;
    return e;
  };
  const ServerSongs index({tagged("1", "A", "Hip-Hop", 1994), tagged("2", "A", "Hip-Hop", 1994), tagged("3", "B", "hip hop; Jazz", 2003),
                           tagged("4", "C", "R&B/Soul", 1999), tagged("5", "D", std::nullopt, 1066), tagged("6", "E", " , ", std::nullopt)});
  CHECK_EQ(NamesOf(index.Genres()), (Names{"Hip-Hop", "Jazz", "R&B/Soul"}));
  const auto titles = [&](const Numbers& ids) { Names out; for (int64_t id : ids) out.push_back(index.AlbumWith(id)->title); return out; };
  const ServerGenre& hipHop = index.Genres()[0];
  CHECK_EQ(hipHop.songCount, 3);
  CHECK_EQ(titles(hipHop.albums), (Names{"B", "A"})); // newest first
  CHECK(index.GenreWith(hipHop.id) == &hipHop && !index.GenreWith("nothing"));
  CHECK_EQ(NamesOf(index.Decades()), (Names{"2000s", "1990s"}));
  CHECK_EQ(titles(index.Decades()[1].albums), (Names{"C", "A"}));
}

TEST(server_index, TheServersAlbumsAndArtistsComeFromItsSongs) {
  const Entry::Name queen{"ar-q", "Queen"};
  const auto opera = [&](const S& id, const S& title, int seconds, int track, std::optional<int> disc) {
    Entry e = MakeEntry(id, title, "Queen", "Opera", seconds);
    e.artistId = "ar-q"; e.artists = e.albumArtists = {queen}; e.albumId = e.coverArt = "al-1"; e.track = track; e.discNumber = disc;
    return e;
  };
  Entry one = opera("s1", "One", 200, 2, 1);
  one.year = 1975;
  one.genre = "Rock";
  Entry duet = MakeEntry("s3", "Duet", "Guest feat. Queen", "Now 100", 190);
  duet.artistId = "ar-g"; duet.artists = {{"ar-g", "Guest"}, queen}; duet.albumId = "al-2"; duet.albumArtists = {{"ar-va", "Various Artists"}}; duet.track = 1;
  // An older server: no IDs, so the album and artist go by name, and Queen is still Queen.
  const ServerSongs index({one, opera("s2", "Two", 180, 1, std::nullopt), duet, MakeEntry("s4", "Loose", "Queen", "Demos"), opera("s5", "Three", 210, 1, 2)});
  CHECK_EQ(NamesOf(index.Albums()), (Names{"Demos", "Now 100", "Opera"}));
  const ServerAlbum& album = index.Albums()[2];
  CHECK_EQ(NamesOf(album.songs), (Names{"Two", "One", "Three"})); // disc 1 in track order, then disc 2
  for (const Song& s : album.songs) {
    CHECK(s.discCount == 2 && s.albumId == album.id && s.artwork == "som-server-cover:al-1");
    CHECK(server_id::IsServer(s.id));
  }
  CHECK(album.artist == "Queen" && album.year == 1975 && album.genre == "Rock");
  CHECK(album.songs[1].durationMs == 200'000 && album.songs[1].trackNumber == 2 && album.songs[1].releaseDate == "1975");

  CHECK_EQ(NamesOf(index.Artists()), (Names{"Guest", "Queen", "Various Artists"}));
  const ServerArtist* artist = index.ArtistWith(album.artistId);
  REQUIRE(artist);
  CHECK(artist->name == "Queen" && artist->songCount == 5);
  CHECK(std::set<int64_t>(artist->albums.begin(), artist->albums.end()) == (std::set<int64_t>{album.id, index.Albums()[0].id}));
  CHECK_EQ(artist->appearsOn, (Numbers{index.Albums()[1].id}));
  REQUIRE(index.ArtistNamed("guest") && index.ArtistNamed("Various Artists"));
  CHECK_EQ(index.ArtistNamed("guest")->appearsOn, (Numbers{index.Albums()[1].id}));
  CHECK_EQ(index.ArtistNamed("Various Artists")->albums, (Numbers{index.Albums()[1].id}));
  CHECK(album.songs[0].artistId == artist->id && index.AlbumWith(album.id) == &album && index.HasSongsFrom(album.AsAlbum()));
  // A server song is its own entry, whatever else shares its title.
  CHECK_EQ(index.EntryFor(album.songs[0])->id, S("s2"));
  CHECK(server_id::Song("s2") == album.songs[0].id && server_id::Song("s2") != server_id::Album("s2"));
}

TEST(server_index, TheServersOwnSongsAreRecommendedByArtist) {
  Rig rig;
  for (const auto& [id, album] : std::vector<std::pair<int, S>>{{1, "A"}, {2, "A"}, {3, "B"}, {4, "B"}}) {
    Entry e = MakeEntry("lib-" + std::to_string(id), "Track " + std::to_string(id), "Band", album);
    e.artistId = "ar-b"; e.albumId = e.coverArt = "al-" + album; e.track = id;
    rig.server.entries.push_back(e);
  }
  rig.Sync();
  CHECK_EQ(NamesOf(rig.index->Albums()), (Names{"A", "B"}));
  CHECK_EQ(NamesOf(rig.index->Artists()), (Names{"Band"}));
  CHECK_EQ(rig.index->AlbumsOf(rig.index->Artists()[0]).own.size(), size_t(2));
  const ServerAlbum& album = rig.index->Albums()[0];
  CHECK(rig.index->OnServer(album.songs).size() == 2 && rig.index->HasSongsFrom(album.AsAlbum()));
  // A server song streams from its own entry, without a search.
  CHECK_EQ(test::Wait(rig.index->StreamFor(album.songs[0])).url, StreamUrl("lib-1"));
  CHECK(rig.server.requests.empty());
  // Picks by an artist take from each album in turn.
  CHECK_EQ(NamesOf(rig.index->SongsByArtistNamed("band", 3)), (Names{"Track 1", "Track 3", "Track 2"}));
  CHECK(rig.index->SongsByArtistNamed("Nobody", 3).empty());
}

TEST(server_index, HomeShelvesOfferYourArtistsAlbumsAndOnesYouHaventPlayed) {
  Rig rig;
  int at = 0;
  for (const auto& [album, artist, year] : std::vector<std::tuple<S, S, int>>{{"Old", "Band", 1990}, {"Mid", "Band", 2005}, {"New", "Band", 2020},
                                                                             {"Solo LP", "Solo", 2010}, {"X", "Other", 2000}, {"Y", "Other", 2001}}) {
    Entry e = MakeEntry("s" + std::to_string(at), album + " song", artist, album);
    e.artistId = "ar-" + artist; e.albumId = "al-" + std::to_string(at++); e.year = year;
    rig.server.entries.push_back(e);
  }
  rig.Sync();
  const ServerIndex& index = *rig.index;
  const ServerAlbum* newest = nullptr;
  for (const auto& a : index.Albums()) if (a.title == "New") newest = &a;
  REQUIRE(newest);
  CHECK_EQ(Titles(index.AlbumsByArtistsNamed({"Band", "Nobody", "solo"}, {}, 10)), (Names{"New", "Solo LP", "Mid", "Old"}));
  CHECK_EQ(Titles(index.AlbumsByArtistsNamed({"Band", "Solo"}, {newest->songs[0]}, 2)), (Names{"Mid", "Solo LP"}));
  CHECK_EQ(Titles(index.AlbumsByArtistsNamed({"Band"}, {CatalogSong("New song", "Band", "New")}, 5)), (Names{"Mid", "Old"}));

  const uint64_t day = ServerIndex::DaySeed(1'800'000'000);
  const auto all = index.AlbumsToTry({}, {}, day, 10);
  CHECK(all.size() == 6 && std::set<const ServerAlbum*>(all.begin(), all.end()).size() == 6);
  const auto today = index.AlbumsToTry({}, {}, day, 3);
  CHECK(today == ServerIndex::AlbumList(all.begin(), all.begin() + 3));
  CHECK(index.AlbumsToTry({today[0]->songs[0]}, {}, day, 3) == ServerIndex::AlbumList(all.begin() + 1, all.begin() + 4));
  const auto without = index.AlbumsToTry({}, {today[1]->id}, day, 10);
  CHECK(std::find(without.begin(), without.end(), today[1]) == without.end());
  std::set<Names> orders;
  for (uint64_t seed = 1; seed <= 10; ++seed) orders.insert(Titles(index.AlbumsToTry({}, {}, seed, 6)));
  CHECK(orders.size() > 1);
  const Rig empty;
  CHECK(empty.index->AlbumsByArtistsNamed({"Band"}, {}, 5).empty() && empty.index->AlbumsToTry({}, {}, day, 5).empty());
}

TEST(server_index, TheDaySeedHoldsUntilMidnight) {
  TIME_ZONE_INFORMATION lisbon{}; // UTC in winter
  const double morning = 1'773'014'460; // 2026-03-09 00:01
  const double night = morning + 23 * 3600 + 58 * 60;
  CHECK_EQ(ServerIndex::DaySeed(morning, &lisbon), uint64_t(20'260'309));
  CHECK_EQ(ServerIndex::DaySeed(night, &lisbon), uint64_t(20'260'309));
  CHECK_EQ(ServerIndex::DaySeed(night + 120, &lisbon), uint64_t(20'260'310));
  TIME_ZONE_INFORMATION tokyo{};
  tokyo.Bias = -9 * 60;
  CHECK_EQ(ServerIndex::DaySeed(morning - 9 * 3600, &tokyo), uint64_t(20'260'309));
}

TEST(server_index, AServerThatIgnoresTheOffsetIsNotAskedForever) {
  Rig rig;
  for (int id = 1; id <= 600; ++id) rig.server.Add(MakeSong(id));
  rig.server.ignoresOffset = true;
  rig.Sync();
  CHECK(rig.server.listings.size() == 2 && rig.index->Count() == 500);
}

TEST(server_index, AListThatStopsHalfwayKeepsTheOldOne) {
  Rig rig;
  rig.server.Add(MakeSong(1));
  rig.Sync();
  for (int id = 2; id <= 700; ++id) rig.server.Add(MakeSong(id));
  rig.server.listingLimit = (int)rig.server.listings.size() + 1; // the second page doesn't come
  rig.Sync();
  CHECK(rig.index->GetState() == State::Failed && rig.index->Count() == 1);
  CHECK(rig.index->AvailabilityOf(MakeSong(1)) == Available("lib-1"));
  CHECK(rig.index->AvailabilityOf(MakeSong(600)).kind == A::Kind::Missing);
}

TEST(server_index, SeededPicksAreTheSameAsSwifts) {
  // SplitMix64's published first outputs for seed 0, then Swift's way of drawing below a bound.
  SeededRandom raw(0);
  CHECK_EQ(raw.Next(), 0xE220A8397B1DCDAFull);
  CHECK_EQ(raw.Next(), 0x6E789E6AA1B965F4ull);
  CHECK_EQ(raw.Next(), 0x06C45D188009454Full);
  SeededRandom picks(0);
  CHECK_EQ(picks.Below(100), 88ull); // the high half of 0xE220… × 100
  CHECK_EQ(picks.Below(100), 43ull);
}

TEST(server_index, AVeryLargeListIsArrangedInGoodTime) {
  std::vector<Entry> entries;
  for (int i = 0; i < 50'000; ++i) {
    Entry e = MakeEntry("s" + std::to_string(i), "Song number " + std::to_string(i), "Artist " + std::to_string(i / 100), "Album " + std::to_string(i / 10));
    e.albumId = "al" + std::to_string(i / 10); e.artistId = "ar" + std::to_string(i / 100); e.track = i % 10 + 1; e.year = 1960 + i % 60; e.genre = "Genre " + std::to_string(i % 40);
    entries.push_back(std::move(e));
  }
  const double start = async::Now();
  const ServerSongs songs(std::move(entries));
  const double took = async::Now() - start;
  if (took > 1) printf("  50,000 songs took %.2f s\n", took);
  CHECK(songs.Albums().size() == 5000 && songs.Artists().size() == 500);
  CHECK(took < 20); // it happens on another thread, but shouldn't take all day even under AddressSanitizer
}
