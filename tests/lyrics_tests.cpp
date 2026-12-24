#include "test.h"
#include <cmath>
#include "fixtures.h"
#include "format.h"
#include "genre.h"
#include "lyrics.h"
#include "server_music.h"

using namespace som;
using fixtures::FakeWeb;
using S = std::string;

namespace som {
static std::ostream& operator<<(std::ostream& out, const LyricLine& l) { return out << l.time << ":\"" << l.text << '"'; }
static std::ostream& operator<<(std::ostream& out, const LyricEmphasis& e) { return out << e.opacity << "/" << e.blur; }
}

TEST(lyrics, CleansDecoratedTitlesAndArtists) {
  CHECK_EQ(lyrics::CleanTitle("Deuces (Remix) [feat. Kanye West, Drake]"), S("Deuces"));
  CHECK_EQ(lyrics::CleanTitle("Song - Single"), S("Song"));
  CHECK_EQ(lyrics::CleanTitle("(Intro)"), S("(Intro)"));
  CHECK_EQ(lyrics::CleanTitle("Open (never closed"), S("Open (never closed"));
  CHECK_EQ(lyrics::CleanTitle("残酷な天使のテーゼ (TV Size)"), S("残酷な天使のテーゼ"));
  CHECK_EQ(lyrics::LeadArtist("Chris Brown & Tyga"), S("Chris Brown"));
  CHECK_EQ(lyrics::LeadArtist("Katy Perry feat. Kanye West"), S("Katy Perry"));
  CHECK_EQ(lyrics::LeadArtist("Katy Perry FEAT. Kanye West"), S("Katy Perry"));
  CHECK_EQ(lyrics::LeadArtist("Lil Nas X"), S("Lil Nas X"));
}

TEST(lyrics, PicksSyncedCandidateClosestInLength) {
  const auto c = [](double seconds, bool synced) { return LyricsCandidate{seconds, "plain", synced ? "[00:01.00]x" : "", false}; };
  CHECK_EQ(lyrics::Pick({c(230, false), c(300, true), c(232, true)}, 231), 2);
  CHECK_EQ(lyrics::Pick({c(300, true), c(100, true)}, 231), -1);
  CHECK_EQ(lyrics::Pick({c(300, true)}, 231), 0);
  CHECK_EQ(lyrics::Pick({LyricsCandidate{231.0}, c(300, true)}, 231), 1); // the first has no words at all
  CHECK_EQ(lyrics::Pick({}, 231), -1);
}

TEST(lyrics, BigLyricsBlurOnlyWhileTheyFollowAPlayingSong) {
  const double reading = 0.564;
  const LyricEmphasis sharp{reading, 0}, current{1, 0};
  for (int i = 0; i < 4; ++i) {
    CHECK_EQ(lyrics::Emphasis(i, -1, false, reading), sharp);
    CHECK_EQ(lyrics::Emphasis(i, -1, true, reading), sharp);
  }
  CHECK_EQ(lyrics::Emphasis(5, 2, false, reading), sharp);
  CHECK_EQ(lyrics::Emphasis(2, 2, false, reading), current);
  CHECK_EQ(lyrics::Emphasis(2, 2, true, reading), current);
  const LyricEmphasis near_ = lyrics::Emphasis(3, 2, true, reading);
  CHECK(std::fabs(near_.opacity - 0.47) < 0.0001 && std::fabs(near_.blur - 1.6) < 0.0001);
  CHECK_EQ(lyrics::Emphasis(1, 2, true, reading), near_);
}

TEST(lyrics, OnlyTheLinesNearTheCurrentOneAreBlurred) {
  const int active = 10;
  int blurred = 0;
  double last = 1;
  for (int i = 0; i <= 40; ++i) {
    const LyricEmphasis look = lyrics::Emphasis(i, active, true, 0.564);
    const int distance = std::abs(i - active);
    CHECK((look.blur > 0) == (distance > 0 && distance <= lyrics::kBlurReach));
    if (look.blur > 0) ++blurred;
    if (i > active && distance <= lyrics::kBlurReach) { CHECK(look.opacity < last); last = look.opacity; }
  }
  CHECK_EQ(lyrics::Emphasis(active + lyrics::kBlurReach + 1, active, true, 0.564), lyrics::kDistant);
  CHECK(lyrics::kDistant.opacity < last);
  CHECK_EQ(blurred, 2 * lyrics::kBlurReach);
}

TEST(lyrics, RepeatedTimestampsOffsetsAndSimultaneousLines) {
  const auto lines = lyrics::Parse("[00:02.00][00:04.00]Chorus\n[00:02.00]Harmony\n[offset:+500]\n[00:01]Intro");
  CHECK_EQ(lines, (std::vector<LyricLine>{{0.5, "Intro"}, {1.5, "Chorus\nHarmony"}, {3.5, "Chorus"}}));
  CHECK_EQ(lyrics::ActiveIndex(lines, 0), -1);
  CHECK_EQ(lyrics::ActiveIndex(lines, 1.5), 1);
  CHECK_EQ(lyrics::ActiveIndex(lines, 99), 2);
  CHECK_EQ(lyrics::ActiveIndex(lines, NAN), -1);
  CHECK_EQ(lyrics::ActiveIndex({}, 0), -1);
}

TEST(lyrics, InvalidTimestampsAndEmptyInstrumentalGaps) {
  const auto lines = lyrics::Parse("[ar:Artist]\n[00:60]bad\n[-1:04]bad\n[00:nan]bad\n[00:02]\n[00:03]Words\n[offset:-1000]");
  CHECK_EQ(lines, (std::vector<LyricLine>{{3, ""}, {4, "Words"}}));
  CHECK_EQ(lyrics::Parse("[00:01.5]a\r\n[00:02]b").size(), size_t(2)); // Windows line ends
  CHECK(lyrics::Parse("plain words").empty() && lyrics::Parse("").empty());
}

TEST(lyrics, LoadOnceAndStayWithTheirSong) {
  FakeWeb web;
  Lyrics store(web.Fetch());
  const Song a = fixtures::MakeSong(1), b = fixtures::MakeSong(2);
  store.LoadFor(a);
  store.LoadFor(a);
  store.LoadFor(b);
  REQUIRE(web.asked.size() == 2);
  CHECK(web.asked[0].url.find("/api/get?track_name=Song%201&artist_name=Artist&album_name=Album%201&duration=180") != S::npos);
  web.Reply(0, 200, R"({"plainLyrics":"One\nTwo","syncedLyrics":"[00:02.50]One\n[00:06]Two","instrumental":false})");
  test::Settle();
  CHECK(store.For(1).state == Load::Ready && store.For(2).state == Load::Loading);
  CHECK_EQ(store.For(1).text, S("One\nTwo"));
  CHECK(store.For(1).lines.size() == 2 && store.For(1).lines[0].time == 2.5);
  web.Reply(1, 200, R"({"plainLyrics":null,"instrumental":true})");
  test::Settle();
  CHECK(store.For(2).instrumental);
}

TEST(lyrics, SearchForTheCleanedTitleThenTheTitleAsItIs) {
  FakeWeb web;
  Lyrics store(web.Fetch());
  Song s = fixtures::MakeSong(1);
  s.title = "Deuces (Remix) [feat. Kanye West]";
  s.artist = "Chris Brown & Tyga";
  s.durationMs = 231'000;
  store.LoadFor(s);
  web.ReplyLast(404, "{}");
  test::Settle();
  CHECK(web.asked.back().url.ends_with("/api/search?track_name=Deuces&artist_name=Chris%20Brown"));
  web.ReplyLast(200, R"([{"duration":100,"syncedLyrics":"[00:01]no"},{"duration":300,"syncedLyrics":"[00:01]no"}])");
  test::Settle();
  CHECK(web.asked.back().url.find("Remix") != S::npos);
  web.ReplyLast(200, R"([{"duration":230,"plainLyrics":"plain"},{"duration":233.4,"plainLyrics":"words","syncedLyrics":"[00:01]words"}])");
  test::Settle();
  CHECK(store.For(1).state == Load::Ready);
  CHECK_EQ(store.For(1).lines.size(), size_t(1));
  CHECK_EQ(store.For(1).text, S("words"));
  CHECK_EQ(web.asked.size(), size_t(3));
}

TEST(lyrics, AFailureCanBeTriedAgainAndMissingLyricsAreNotOne) {
  FakeWeb web;
  Lyrics store(web.Fetch());
  const Song s = fixtures::MakeSong(1);
  store.LoadFor(s);
  web.ReplyLast(503);
  test::Settle();
  web.ReplyLast(200, "[]");
  test::Settle();
  CHECK(store.For(1).state == Load::Failed);
  store.LoadFor(s);
  CHECK_EQ(web.asked.size(), size_t(2)); // only when asked to
  store.LoadFor(s, true);
  web.ReplyLast(0);
  test::Settle();
  CHECK(store.For(1).state == Load::Failed);
  CHECK_EQ(web.asked.size(), size_t(3)); // no connection: nothing to search with
  store.LoadFor(s, true);
  web.ReplyLast(404);
  test::Settle();
  web.ReplyLast(200, "[]");
  test::Settle();
  CHECK(store.For(1).state == Load::Ready && store.For(1).text.empty());
  const Song left = fixtures::MakeSong(2);
  const auto cancel = CancelToken::Make();
  store.LoadFor(left, false, cancel);
  cancel.Cancel();
  web.ReplyLast(0);
  test::Settle();
  CHECK(store.For(2).state == Load::Idle);
}

TEST(format, TheAlbumIsLeftOutWhenItOnlyRepeatsTheTitle) {
  CHECK_EQ(format::ArtistAndAlbum("Vacations", "Changes", "Telephones"), S("Vacations — Changes"));
  CHECK_EQ(format::ArtistAndAlbum("Miguel", "Sky Walker - Single", "Sky Walker"), S("Miguel"));
  CHECK_EQ(format::ArtistAndAlbum("Miguel", "Sky Walker", "Sky Walker (feat. Travis Scott)"), S("Miguel"));
  CHECK_EQ(format::ArtistAndAlbum("Beyoncé", "RENAISSANCE", "Renaissance"), S("Beyoncé"));
  CHECK_EQ(format::ArtistAndAlbum("Artist", "Night Drive - EP", "Intro"), S("Artist — Night Drive"));
  CHECK_EQ(format::ArtistAndAlbum("Artist", "", "Intro"), S("Artist"));
  CHECK_EQ(format::ArtistAndAlbum("", "Album", "Intro"), S("Album"));
}

TEST(format, ClocksDatesAndSummaries) {
  CHECK_EQ(format::Clock(0), S("0:00"));
  CHECK_EQ(format::Clock(65.9), S("1:05"));
  CHECK_EQ(format::Clock(3600), S("60:00"));
  CHECK_EQ(format::Clock(-3), S("0:00"));
  CHECK_EQ(format::Clock(NAN), S("0:00"));
  CHECK_EQ(format::LongDate("2026-01-09T08:00:00Z"), S("January 9, 2026"));
  CHECK_EQ(format::LongDate("2026-13-09"), S("2026"));
  CHECK_EQ(format::LongDate("1999"), S("1999"));
  CHECK_EQ(format::Year("2026-01-09"), S("2026"));
  CHECK_EQ(format::Summary({fixtures::MakeSong(1)}), S("1 song, 3 minutes"));
  CHECK_EQ(format::Summary({}), S("0 songs, 0 minutes"));
  CHECK_EQ(format::Greeting(4), S("Good night"));
  CHECK_EQ(format::Greeting(5), S("Good morning"));
  CHECK_EQ(format::Greeting(12), S("Good afternoon"));
  CHECK_EQ(format::Greeting(17), S("Good evening"));
  CHECK_EQ(format::Greeting(22), S("Good night"));
  CHECK_EQ(format::AlbumTitle("Sky Walker - Single").kind, S("Single"));
}

TEST(format, GenresAreMatchedByNameAndAlias) {
  CHECK_EQ(MusicGenre::All().size(), size_t(16));
  REQUIRE(MusicGenre::Matching("hip-hop") && MusicGenre::With(1153));
  CHECK_EQ(MusicGenre::Matching("hip-hop")->id, 18);
  CHECK_EQ(MusicGenre::Matching("URBANO LATINO")->id, 12);
  CHECK(!MusicGenre::Matching("Skiffle"));
  CHECK_EQ(MusicGenre::With(1153)->name, S("Metal"));
}

// Worked out from the definition: FNV-1a over "kind:id", with the top bit set. The Mac makes the
// same ones, so a server song liked there is the same song here.
TEST(format, ServerIdsAreNegativeAndTheSameEverywhere) {
  const auto fnv = [](const S& s) { uint64_t h = 14695981039346656037ull; for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; } return (int64_t)(h | 0x8000000000000000ull); };
  CHECK_EQ(server_id::Song("abc"), fnv("song:abc"));
  CHECK_EQ(server_id::Album("é"), fnv("album:é"));
  CHECK(server_id::Song("abc") != server_id::Artist("abc"));
  CHECK(server_id::IsServer(server_id::Artist("")) && !server_id::IsServer(5));
  CHECK_EQ(server_cover::Artwork("al-1"), S("som-server-cover:al-1"));
  CHECK_EQ(server_cover::Id("som-server-cover:al-1"), S("al-1"));
  CHECK(server_cover::Artwork("").empty() && server_cover::Id("https://x/100x100bb.jpg").empty());
}
