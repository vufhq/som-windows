#include "test.h"
#include "catalog.h"
#include "fixtures.h"

using namespace som;
using fixtures::FakeWeb;
using fixtures::Ids;
using S = std::string;
using Numbers = std::vector<int64_t>;

static S Track(int64_t id, const S& more = "") {
  const S n = std::to_string(id);
  return "{\"wrapperType\":\"track\",\"kind\":\"song\",\"trackId\":" + n + ",\"trackName\":\"Song " + n + "\"" + more + "}";
}
static S Results(const S& items) { return "{\"results\":[" + items + "]}"; }
static S AlbumJson(int64_t id, const S& title, const S& date, bool isExplicit = false) {
  return "{\"wrapperType\":\"collection\",\"collectionId\":" + std::to_string(id) + ",\"collectionName\":\"" + title + "\",\"artistId\":5,\"releaseDate\":\"" + date +
         "\"" + (isExplicit ? ",\"collectionExplicitness\":\"explicit\"" : "") + "}";
}

TEST(catalog, TheStorefrontFollowsTheRegion) {
  FakeWeb web;
  CHECK_EQ(Catalog(web.Fetch(), "GB").CountryName(), S("the United Kingdom"));
  CHECK_EQ(Catalog(web.Fetch(), "DE").CountryName(), S("Germany"));
  Catalog catalog(web.Fetch(), "DE");
  catalog.LoadTopIfNeeded();
  catalog.LoadTopIfNeeded();
  REQUIRE(web.asked.size() == 2);
  CHECK_EQ(web.asked[0].url, S("https://rss.marketingtools.apple.com/api/v2/de/music/most-played/25/songs.json"));
  CHECK_EQ(web.asked[1].url, S("https://rss.marketingtools.apple.com/api/v2/de/music/most-played/20/albums.json"));
}

TEST(catalog, TheChartKeepsItsOrderThroughTheLookup) {
  FakeWeb web;
  Catalog catalog(web.Fetch(), "US");
  catalog.LoadTopIfNeeded();
  web.Reply(0, 200, R"({"feed":{"results":[{"id":"3"},{"id":"1"},{"id":"2"}]}})");
  web.Reply(1, 200, R"({"feed":{"results":[{"id":"9","name":"Nine","artistName":"A","artistId":"7","genres":[{"name":"Pop"}],"contentAdvisoryRating":"Explict"},{"id":"","name":"none"}]}})");
  test::Settle();
  REQUIRE(web.asked.size() == 3);
  CHECK_EQ(web.asked[2].url, S("https://itunes.apple.com/lookup?id=3,1,2&country=us"));
  CHECK(catalog.Top().songsState == Load::Loading && catalog.Top().albumsState == Load::Ready);
  CHECK(catalog.Top().albums.size() == 1 && catalog.Top().albums[0].genre == "Pop" && catalog.Top().albums[0].explicit_ && catalog.Top().albums[0].artistId == 7);
  web.Reply(2, 200, Results(Track(1) + "," + Track(3)));
  test::Settle();
  CHECK_EQ(Ids(catalog.Top().songs), (Numbers{3, 1}));
}

TEST(catalog, AFailedChartLoadsAgainOnRetryAlone) {
  FakeWeb web;
  Catalog catalog(web.Fetch(), "US");
  catalog.LoadTopIfNeeded();
  web.Reply(0, 500);
  web.Reply(1, 200, R"({"feed":{"results":[{"id":"9","name":"Nine"}]}})");
  test::Settle();
  CHECK(catalog.Top().songsState == Load::Failed);
  catalog.LoadTopIfNeeded();
  CHECK_EQ(web.asked.size(), size_t(2));
  catalog.RetryTop();
  REQUIRE(web.asked.size() == 3);
  CHECK(web.asked[2].url.find("songs.json") != S::npos);
}

TEST(catalog, SearchWaitsForAllThreeAndIgnoresAnOlderQuery) {
  FakeWeb web;
  Catalog catalog(web.Fetch(), "US");
  catalog.PerformSearch(" a ");
  CHECK(web.asked.empty() && catalog.Search().state == Load::Idle && catalog.Search().query == "a");
  catalog.PerformSearch("old");
  catalog.PerformSearch("né w");
  REQUIRE(web.asked.size() == 6);
  CHECK(web.asked[0].cancel.Cancelled() && !web.asked[3].cancel.Cancelled());
  CHECK_EQ(web.asked[3].url, S("https://itunes.apple.com/search?media=music&entity=song&limit=25&term=n%C3%A9%20w&country=us"));
  for (int i = 0; i < 3; ++i) web.Reply(i, 200, Results(Track(99)));
  test::Settle();
  CHECK(catalog.Search().state == Load::Loading && catalog.Search().songs.empty());
  web.Reply(3, 200, Results(Track(1) + ",{\"kind\":\"music-video\",\"trackId\":2,\"trackName\":\"Video\"}"));
  web.Reply(4, 200, Results(AlbumJson(1, "Same", "2020") + "," + AlbumJson(2, "SAME", "2021") + "," + AlbumJson(3, "Other", "2019")));
  test::Settle();
  CHECK(catalog.Search().state == Load::Loading);
  web.Reply(5, 0);
  test::Settle();
  CHECK(catalog.Search().state == Load::Ready);
  CHECK_EQ(Ids(catalog.Search().songs), (Numbers{1}));
  CHECK_EQ(Ids(catalog.Search().albums), (Numbers{1, 3})); // as iTunes ranked them
  catalog.PerformSearch("né w ");
  CHECK_EQ(web.asked.size(), size_t(6));
}

TEST(catalog, ASearchThatFailedCanBeRetried) {
  FakeWeb web;
  Catalog catalog(web.Fetch(), "US");
  catalog.PerformSearch("name");
  for (int i = 0; i < 3; ++i) web.Reply(i, 0);
  test::Settle();
  CHECK(catalog.Search().state == Load::Failed);
  catalog.RetrySearch();
  CHECK(web.asked.size() == 6 && catalog.Search().state == Load::Loading && catalog.Search().query == "name");
}

TEST(catalog, AlbumsListTheirSongsInDiscAndTrackOrder) {
  FakeWeb web;
  Catalog catalog(web.Fetch(), "US");
  CHECK(catalog.AlbumFor(5).state == Load::Idle);
  catalog.LoadAlbumIfNeeded(5);
  catalog.LoadAlbumIfNeeded(5);
  REQUIRE(web.asked.size() == 1);
  CHECK(web.asked[0].url.ends_with("/lookup?entity=song&limit=200&id=5&country=us"));
  web.Reply(0, 200, Results(AlbumJson(5, "Five", "2020") + "," + Track(1, ",\"discNumber\":2,\"trackNumber\":1") + "," + Track(2, ",\"trackNumber\":2") + "," + Track(3, ",\"trackNumber\":1")));
  test::Settle();
  CHECK(catalog.AlbumFor(5).state == Load::Ready && catalog.AlbumFor(5).album.title == "Five");
  CHECK_EQ(Ids(catalog.AlbumFor(5).songs), (Numbers{3, 2, 1}));
  catalog.LoadAlbumIfNeeded(6);
  web.Reply(1, 200, Results("")); // not sold in this country
  test::Settle();
  CHECK(catalog.AlbumFor(6).state == Load::Failed);
}

TEST(catalog, ArtistsShowOneEditionOfEachAlbumNewestFirst) {
  FakeWeb web;
  Catalog catalog(web.Fetch(), "US");
  catalog.LoadArtistIfNeeded(5);
  REQUIRE(web.asked.size() == 2);
  web.Reply(0, 200, Results("{\"wrapperType\":\"artist\",\"artistId\":5,\"artistName\":\"Five\",\"primaryGenreName\":\"Rock\",\"artistLinkUrl\":\"https://x\"}," +
                            AlbumJson(1, "Old", "2001") + "," + AlbumJson(2, "New", "2020") + "," + AlbumJson(3, "New", "2020", true)));
  test::Settle();
  CHECK(catalog.ArtistFor(5).state == Load::Loading); // its songs are still on their way
  web.Reply(1, 200, Results("{\"wrapperType\":\"artist\",\"artistId\":5,\"artistName\":\"Five\"}," + Track(8)));
  test::Settle();
  const ArtistPage& page = catalog.ArtistFor(5);
  CHECK(page.state == Load::Ready && page.artist.name == "Five" && page.artist.genre == "Rock" && page.viewUrl == "https://x");
  CHECK_EQ(Ids(page.albums), (Numbers{3, 1}));
  CHECK_EQ(Ids(page.songs), (Numbers{8}));
}

TEST(catalog, GenreChartsComeFromTheOlderFeedAndAreShared) {
  FakeWeb web;
  Catalog catalog(web.Fetch(), "US");
  catalog.LoadGenreIfNeeded(14);
  catalog.LoadGenreIfNeeded(14);
  REQUIRE(web.asked.size() == 1);
  CHECK_EQ(web.asked[0].url, S("https://itunes.apple.com/us/rss/topsongs/limit=50/genre=14/json"));
  web.Reply(0, 200, R"({"feed":{"entry":[{"id":{"attributes":{"im:id":"2"}}},{"id":{}},{"id":{"attributes":{"im:id":"1"}}}]}})");
  test::Settle();
  web.Reply(1, 200, Results(Track(1) + "," + Track(2)));
  test::Settle();
  CHECK_EQ(Ids(catalog.GenreFor(14).songs), (Numbers{2, 1}));
  const auto again = test::Wait(catalog.GenreChart(14));
  CHECK(again && again->size() == 2 && web.asked.size() == 2);
  catalog.LoadGenreIfNeeded(15);
  web.Reply(2, 200, R"({"feed":{"entry":{"id":{"attributes":{"im:id":"7"}}}}})"); // a lone entry isn't in a list
  test::Settle();
  REQUIRE(web.asked.size() == 4);
  CHECK(web.asked[3].url.find("lookup?id=7&") != S::npos);
  web.Reply(3, 503);
  test::Settle();
  CHECK(catalog.GenreFor(15).state == Load::Failed);
  catalog.RetryGenre(15);
  CHECK(catalog.GenreFor(15).state == Load::Loading);
}

TEST(catalog, ArtistsTopSongsAreGroupedByArtist) {
  FakeWeb web;
  Catalog catalog(web.Fetch(), "US");
  CHECK(test::Wait(catalog.TopSongs({}, 5))->empty() && web.asked.empty());
  const auto task = catalog.TopSongs({7, 8}, 5);
  REQUIRE(web.asked.size() == 1);
  CHECK_EQ(web.asked[0].url, S("https://itunes.apple.com/lookup?id=7,8&entity=song&limit=5&sort=popular&country=us"));
  web.Reply(0, 200, Results(Track(1, ",\"artistId\":7") + "," + Track(2, ",\"artistId\":8") + "," + Track(3, ",\"artistId\":7")));
  test::Settle();
  REQUIRE(task.Done() && task.Value());
  CHECK_EQ(Ids(task.Value()->at(7)), (Numbers{1, 3}));
}
