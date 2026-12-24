// The interface on a music server, an account service and a catalog that are all on this PC: what each screen says
// in each of its states, and what pressing things does.
#include <algorithm>
#include "secrets.h"
#include "settings.h"
#include "stage.h"
#include "test.h"

using namespace som;
using stage::Elsewhere;
using stage::Stage;
using Section = Shell::Section::Kind;
using S = std::string;

namespace {

// Two of the server's albums as the catalog has them, and a song it doesn't have.
struct Chart {
  std::vector<Song> songs;
  std::vector<Album> albums;
  explicit Chart(Stage& on) {
    songs = on.FromCatalog("Glass Highway", 71);
    for (const Song& s : on.FromCatalog("Neon Orchard", 72)) songs.push_back(s);
    songs.insert(songs.begin() + 2, Elsewhere(9001, "Nowhere Song"));
    albums = {stage::AlbumOf(songs[0]), stage::AlbumOf(songs[5]), stage::AlbumOf(songs[2])};
    on.web.Chart(songs, albums);
  }
};

} // namespace

// --- Signing in ---

TEST(ui_account, SigningInOpensTheApp) {
  Stage on({.signedIn = false});
  CHECK(on.Shows("Sign in to pick up where you left off."));
  CHECK(on.Shows("Your playlists sync to your som account. Liked and recently played songs stay on this device."));
  CHECK(!on.Has("submit"));
  on.Picture("sign-in");
  on.Press("email");
  on.Type(stage::kEmail);
  CHECK(!on.Has("submit"));
  on.Key(ImGuiKey_Enter); // on to the password
  on.Type("a-long-password");
  CHECK(on.Has("submit"));
  on.Press("submit");
  REQUIRE(on.UntilSays("Recently Played"));
  CHECK(!on.Has("submit"));
  test::Wait(on.app->SignOut());
  on.Frame(3);
  CHECK(on.Shows("Sign in to pick up where you left off."));
  on.Press("password"); // the address is filled in from last time
  on.Type("a-long-password");
  on.Key(ImGuiKey_Enter);
  CHECK(on.UntilSays("Recently Played"));
}

TEST(ui_account, AWrongPasswordSaysSo) {
  Stage on({.signedIn = false});
  on.Press("email");
  on.Type(stage::kEmail);
  on.Press("password");
  on.Type(fake::AccountServer::kWrongPassword);
  on.Press("submit");
  REQUIRE(on.UntilSays("That email and password don't match."));
  on.Picture("sign-in-wrong");
  CHECK(on.Has("submit"));
  on.accounts.Stop();
  on.Press("submit");
  CHECK(on.UntilSays("som can't reach its account service."));
}

TEST(ui_account, ANewAccountNeedsAnInviteCode) {
  Stage on({.signedIn = false});
  on.Click("Create account");
  CHECK(on.Shows("You'll need an invite code from someone who runs som."));
  CHECK(on.Shows("som accounts are invite-only. Each code works once."));
  CHECK(on.Shows("Password (8 or more characters)"));
  on.Press("email");
  on.Type(stage::kEmail);
  on.Key(ImGuiKey_Enter);
  on.Type("short");
  on.Key(ImGuiKey_Enter);
  on.Type("smtry-222");
  CHECK(!on.Has("submit"));
  on.Press("password");
  on.Type("-no-longer");
  on.Picture("create-account");
  REQUIRE(on.Has("submit"));
  on.Press("submit");
  CHECK(on.UntilSays("Recently Played"));
}

TEST(ui_account, ABuildWithoutAnAccountServiceSaysSo) {
  Stage on({.project = false});
  CHECK(on.Says("This build of som isn't connected to an account service."));
  CHECK(!on.Has("email"));
  on.Picture("not-connected");
}

// --- Home ---

TEST(ui_home, HomeFillsInAsAnswersArrive) {
  Stage on;
  REQUIRE(on.SongsArrived());
  CHECK(on.Shows("For you"));
  CHECK(on.Shows("Popular right now. Like songs and make playlists, and this learns what you like."));
  CHECK(!on.Shows("Play all"));
  on.Picture("home-loading");
  const Chart chart(on);
  on.web.Fail("rss/topsongs");
  REQUIRE(on.UntilSays("Play all"));
  CHECK(on.Shows("Radio Silence"));
  CHECK(!on.Shows("Nowhere Song")); // it isn't on the server
  CHECK(!on.Shows("Continue listening"));
  on.Picture("home-new");

  on.Press("play all");
  CHECK(on.UntilSays("Continue listening"));
  CHECK(!on.Shows("Popular right now. Like songs and make playlists, and this learns what you like."));
}

TEST(ui_home, EachChipHasItsPage) {
  Stage on;
  REQUIRE(on.SongsArrived());
  const Chart chart(on);
  on.Click("Discover");
  REQUIRE(on.UntilSays("Radio Silence"));
  CHECK(on.Shows("Top Songs") && on.Says("Most played in "));
  CHECK(!on.Shows("Nowhere Song")); // it isn't on the server
  on.Picture("home-discover");
  on.Click("Genres");
  CHECK(on.Shows("Electronic") && on.Shows("Jazz"));
  CHECK_EQ(on.Count("2 albums"), 4); // Jazz, Rock, Electronic and Alternative
  on.Picture("home-genres");
  on.Click("Albums", 0); // the last is the sidebar's
  CHECK(on.Shows("12 albums on your server") && on.Shows("Concrete Garden"));
  on.Picture("home-albums");
  on.Click("Artists", 0);
  CHECK(on.Shows("Play and like a few songs, and the artists you listen to most show up here."));
  CHECK(on.Shows("9 artists on your server"));
  on.Picture("home-artists");
  on.Click("Library", 0);
  CHECK(on.Shows("Make a playlist with +, or from any song's menu."));
  CHECK_EQ(on.Count("0 songs"), 2);
  on.Picture("home-library");
}

TEST(ui_home, ChartsThatDidntLoadCanBeTriedAgain) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.web.Fail("songs.json");
  on.Click("Discover");
  REQUIRE(on.UntilSays("The charts didn't load."));
  on.Picture("home-discover-failed");
  const int asked = on.web.Asked("songs.json");
  const Chart chart(on);
  on.Click("Try again", 0);
  CHECK_EQ(on.web.Asked("songs.json"), asked + 1);
  CHECK(on.UntilSays("Radio Silence"));
}

TEST(ui_home, ASlimBarStaysOnceTheChipsHaveScrolledAway) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Click("Albums", 0);
  CHECK(!on.Has("som"));
  on.Wheel({700, 400}, -5);
  REQUIRE(on.Until([&] { return on.Has("som"); }));
  on.Rest(0.5);
  on.Picture("home-slim-bar");
  on.Press("som"); // back to the top
  CHECK(on.Until([&] { return !on.Has("som"); }));
}

TEST(ui_home, WithoutAMusicServerItSaysWhereToAddOne) {
  Stage on({.server = false});
  const Chart chart(on);
  on.Frame(3);
  CHECK(on.Says("Add your music server in Settings to see your music here."));
  on.Picture("home-no-server");
  on.Shell().Show(Section::Albums);
  on.Frame(2);
  CHECK(on.Shows("No music server"));
  on.Picture("albums-no-server");
}

// --- Explore, albums and artists ---

TEST(ui_pages, ExploreLeadsToGenresAndDecades) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Click("Explore");
  CHECK(on.Shows("12 albums · 9 artists · 8 genres on your server"));
  on.Picture("explore");
  on.Click("Rock");
  CHECK(on.Shows("2 albums · 8 songs"));
  CHECK(on.Shows("Glass Highway") && on.Shows("Everything After") && !on.Shows("Neon Orchard"));
  on.Picture("genre");
  on.Press("back");
  CHECK(on.Shows("Decades"));
  CHECK(on.Has("forward"));
  on.Click("1960s");
  CHECK(on.Shows("Paper Lanterns") && on.Shows("Harbour Lights") && !on.Shows("Glass Highway"));
  on.Picture("decade");
  CHECK(!on.Has("forward")); // a new way was taken
  on.Press("back");
  on.Press("forward");
  CHECK(on.Shows("Paper Lanterns"));
}

TEST(ui_pages, AnAlbumOnTheServerPlaysAndShowsItIsPlaying) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Shell().Show(Section::Albums);
  on.Frame(2);
  CHECK(on.Shows("12 albums"));
  on.Picture("albums");
  on.Click("Paper Lanterns");
  CHECK(on.Shows("Jazz · 1964"));
  CHECK(on.Says("5 songs"));
  CHECK(on.Shows("Track 2") && on.Shows("Track 10"));
  on.Click("Play");
  REQUIRE(on.Until([&] { return on.app->player.Loaded(); }));
  CHECK(on.Shows("Pause"));
  CHECK_EQ(on.app->player.Current()->title, S("Paper Lanterns"));
  on.Picture("server-album");
  on.Click("Pause");
  CHECK(!on.app->player.ShowPlaying());
  on.Click("The Tidewater Trio", 0);
  CHECK(on.Shows("ARTIST") && on.Shows("Harbour Lights"));
  on.Picture("server-artist");
}

TEST(ui_pages, TheServersAlbumsAndArtistsCanBeSearched) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Shell().Show(Section::Albums);
  on.Frame(2);
  on.Press("search");
  on.Type("quill glass");
  CHECK(on.Shows("Glass Highway") && !on.Shows("Everything After") && !on.Shows("Small Hours"));
  on.Type("x");
  CHECK(on.Shows("No matches"));
  on.Picture("albums-no-matches");
  on.Press("clear search");
  CHECK(on.Shows("Small Hours"));
  on.Shell().Show(Section::Artists);
  on.Frame(2);
  on.Press("search");
  on.Type("bjork olafs"); // without the accents
  CHECK(on.Shows("Anna Björk Ólafs") && !on.Shows("Mara Quill"));
  on.Picture("artists-searched");
}

TEST(ui_pages, ACatalogAlbumShowsOnlyWhatIsOnTheServer) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Ui().Go(Route::Album(71));
  on.Frame(2);
  on.Picture("catalog-album-loading");
  on.web.Fail("&id=71");
  REQUIRE(on.UntilSays("This album didn't load."));
  std::vector<Song> songs = on.FromCatalog("Glass Highway", 71);
  Album album = stage::AlbumOf(songs[0]);
  songs.push_back(Elsewhere(9002, "Only On Apple's"));
  album.copyright = "℗ 1977 Quill Records";
  on.web.Answer("&id=71", stage::Web::Json(songs, {album}));
  on.Click("Try again");
  REQUIRE(on.UntilSays("Fourteen Hours"));
  CHECK(!on.Shows("Only On Apple's"));
  CHECK(on.Shows("1 more song isn't on your server yet."));
  CHECK(on.Shows("Rock · 1977"));
  on.Picture("catalog-album");
  on.Wheel({700, 500}, -9);
  CHECK(on.Shows("℗ 1977 Quill Records"));
  on.Wheel({700, 500}, 9);
  on.Click("Apple Music ↗");
  CHECK_EQ(on.opened, (std::vector<S>{"https://music.example/album/71"}));
}

TEST(ui_pages, ACatalogAlbumWithNothingOnTheServerSaysSo) {
  Stage on;
  REQUIRE(on.SongsArrived());
  const Song song = Elsewhere(9003, "Far Away");
  on.web.Answer("&id=" + std::to_string(song.albumId), stage::Web::Json({song}, {stage::AlbumOf(song)}));
  on.Ui().Go(Route::Album(song.albumId));
  REQUIRE(on.UntilSays("None of this album's songs are on your server."));
  CHECK(!on.Has("Shuffle"));
  on.Picture("catalog-album-missing");
}

TEST(ui_pages, ACatalogArtistShowsSongsAlbumsAndSingles) {
  Stage on;
  REQUIRE(on.SongsArrived());
  std::vector<Song> songs = on.FromCatalog("Glass Highway", 71);
  Album one = stage::AlbumOf(songs[0]), single = one;
  single.id = 79;
  single.title = "Homing - Single";
  one.artistId = single.artistId = 710;
  on.web.Artist(710, "Mara Quill", songs, {one, single});
  on.Ui().Go(Route::Artist(710));
  REQUIRE(on.UntilSays("Top songs"));
  CHECK(on.Shows("Mara Quill") && on.Shows("Radio Silence"));
  on.Picture("catalog-artist");
  on.Wheel({700, 500}, -9);
  CHECK(on.Shows("Albums") && on.Shows("Singles & EPs") && on.Says("Homing"));
  on.Picture("catalog-artist-end");
}

TEST(ui_pages, AListThatCouldntBeFetchedCanBeTriedAgain) {
  Stage on;
  on.music.Stop();
  on.Shell().Show(Section::Albums);
  // The first list may have been on its way already: what matters is what it says without one.
  if (on.app->serverIndex.Albums().empty() && on.Until([&] { return on.app->serverIndex.GetState() == ServerIndex::State::Failed; }, 25)) {
    on.Frame();
    CHECK(on.Shows("som couldn't get the list of songs on your server, or it has none yet."));
    on.Picture("albums-failed");
  }
}

// --- Search ---

TEST(ui_search, SongsThatArentOnTheServerAreGreyedOut) {
  Stage on;
  REQUIRE(on.SongsArrived());
  const Chart chart(on);
  on.web.Search(chart.songs, chart.albums, {{710, "Mara Quill", "Rock"}, {990, "Nobody Here", "Pop"}});
  on.Click("Search", 0);
  CHECK(on.Shows("Find any song"));
  on.Picture("search-empty");
  on.Press("search");
  on.Type("g");
  on.Rest(0.5);
  CHECK_EQ(on.web.Asked("/search?"), 0); // too short to look for
  on.Type("lass");
  REQUIRE(on.UntilSays("TOP RESULT"));
  CHECK_EQ(on.web.Asked("/search?"), 3); // once, for the three kinds
  CHECK(on.Shows("Results for “glass”"));
  CHECK(on.Shows("Nowhere Song"));
  on.Picture("search");
  on.Click("Nowhere Song");
  CHECK(on.app->player.Current() == nullptr);
  on.Click("Radio Silence");
  REQUIRE(on.app->player.Current() != nullptr);
  CHECK_EQ(on.app->player.Current()->title, S("Radio Silence"));
}

TEST(ui_search, WhatDidntGoThroughOrWasntFoundSaysSo) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.web.Fail("/search?");
  on.Shell().Show(Section::Search);
  on.Frame(2);
  on.Press("search");
  on.Type("anything");
  REQUIRE(on.UntilSays("Search didn't go through."));
  on.Picture("search-failed");
  on.web.Answer("/search?", "{\"results\":[]}");
  on.Click("Try again");
  REQUIRE(on.UntilSays("No results"));
  on.Picture("search-nothing");
}

// --- Liked, recent and playlists ---

TEST(ui_library, LikingASongFromItsMenuKeepsIt) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Shell().Show(Section::Liked);
  on.Frame(2);
  CHECK(on.Shows("No liked songs yet"));
  on.Picture("liked-empty");
  const Chart chart(on);
  on.Shell().Show(Section::Home);
  on.Frame();
  on.Click("Discover");
  REQUIRE(on.UntilSays("Radio Silence"));
  on.RightClick("Radio Silence");
  CHECK(on.Shows("Play next") && on.Shows("Add to queue") && on.Shows("Not interested") && on.Shows("Go to album") && on.Shows("Go to artist"));
  on.Picture("song-menu");
  on.Click("Add to Liked songs");
  CHECK(on.app->IsLiked(chart.songs[1]));
  CHECK(!on.Shows("Play next")); // the menu closed
  on.Click("Liked Songs");
  CHECK(on.Shows("1 song") && on.Shows("Radio Silence"));
  on.Picture("liked");
  on.RightClick("Radio Silence");
  on.Click("Open in Apple Music");
  CHECK_EQ(on.opened, (std::vector<S>{chart.songs[1].viewUrl}));
  on.RightClick("Radio Silence");
  on.Click("Remove from Liked songs");
  CHECK(on.Shows("No liked songs yet"));
}

TEST(ui_library, RecentlyPlayedCanBeCleared) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Shell().Show(Section::Recent);
  on.Frame(2);
  CHECK(on.Shows("Nothing played yet"));
  for (const Song& song : on.FromCatalog("Neon Orchard", 72)) on.app->library.AddRecent(song);
  on.app->library.ToggleLike(on.FromCatalog("Neon Orchard", 72)[0]);
  on.Frame(2);
  CHECK(on.Shows("4 songs") && on.Shows("Night Bus") && on.Shows("Albums"));
  on.Picture("recent");
  on.Click("Clear");
  CHECK(on.Shows("Clear recently played?") && on.Shows("Liked songs aren't affected."));
  on.Key(ImGuiKey_Escape);
  CHECK(on.Shows("Night Bus") && !on.Shows("Clear recently played?"));
  on.Click("Clear");
  on.Press("commit");
  CHECK(on.Shows("Nothing played yet"));
  CHECK_EQ(on.app->library.Liked().size(), size_t(1));
}

TEST(ui_library, APlaylistIsMadeFilledRenamedReorderedAndDeleted) {
  Stage on;
  REQUIRE(on.SongsArrived());
  CHECK(on.Shows("No playlists yet"));
  on.Press("new playlist");
  CHECK(on.Shows("New playlist"));
  on.Type("Night drive"); // the name has the cursor
  on.Picture("new-playlist");
  on.Key(ImGuiKey_Enter);
  REQUIRE(on.UntilSays("Created Night drive"));
  on.Picture("notice");
  on.Click("Night drive");
  CHECK(on.Shows("Add songs from any song's menu: Add to playlist, then “Night drive”."));
  on.Picture("playlist-empty");

  const Chart chart(on);
  on.Shell().Show(Section::Home);
  on.Frame();
  on.Click("Discover");
  REQUIRE(on.UntilSays("Radio Silence"));
  for (const char* title : {"Glass Highway", "Radio Silence", "Night Bus"}) {
    on.RightClick(title, 0);
    on.MoveTo(Stage::Middle(on.Where("Add to playlist")));
    REQUIRE(on.UntilSays("New Playlist…"));
    on.Click("Night drive");
    CHECK(on.Shows("Added to Night drive"));
  }
  REQUIRE(on.app->playlists.Playlists().size() == 1);
  const Uuid id = on.app->playlists.Playlists()[0].id;
  const auto titles = [&] { std::vector<S> out; for (const auto& e : on.app->playlists.Find(id)->entries) out.push_back(e.song.title); return out; };
  CHECK_EQ(titles(), (std::vector<S>{"Glass Highway", "Radio Silence", "Night Bus"}));

  on.Shell().Show(Shell::Section::Of(id));
  on.Frame(2);
  CHECK(on.Says("3 songs"));
  on.Picture("playlist");
  on.Drag(Stage::Middle(on.Where("Glass Highway")), {700, on.Where("Night Bus").Bottom() + 30});
  CHECK_EQ(titles(), (std::vector<S>{"Radio Silence", "Night Bus", "Glass Highway"}));
  CHECK(on.app->player.Current() == nullptr); // a drag isn't a click
  on.RightClick("Night Bus");
  on.Click("Remove from this playlist");
  CHECK_EQ(titles(), (std::vector<S>{"Radio Silence", "Glass Highway"}));

  on.Press("options");
  on.Click("Rename");
  CHECK(on.Shows("Rename playlist"));
  on.Type("Late drive"); // over the old name, which is selected
  on.Press("commit");
  CHECK(on.Shows("Late drive") && !on.Shows("Night drive"));

  REQUIRE(on.Until([&] { return on.app->playlists.UnsentCount() == 0 && on.app->playlists.GetSync() == PlaylistStore::Sync::Idle; }));
  CHECK_EQ(on.accounts.PlaylistNames(stage::kEmail), (std::vector<S>{"Late drive"}));
  on.Press("options");
  on.Click("Delete playlist");
  CHECK(on.Shows("Delete “Late drive”?") && on.Shows("It's removed from your account on every device."));
  on.Picture("delete-playlist");
  on.Press("commit");
  CHECK(on.Shell().Current().kind == Section::Home); // its page closed
  CHECK(on.Shows("No playlists yet"));
}

TEST(ui_library, PlaylistsSayWhenTheyArentSynced) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.accounts.Stop();
  on.app->playlists.Create("Kept here", "", {});
  on.Ui().Go({Route::Kind::Playlists});
  REQUIRE(on.UntilSays("Offline"));
  CHECK(on.Shows("Kept here"));
  on.Picture("playlists-offline");
}

// --- Playing ---

namespace {
bool Start(Stage& on, const char* album = "Paper Lanterns") {
  if (!on.SongsArrived()) return false;
  for (const ServerAlbum& a : on.app->serverIndex.Albums()) if (a.title == album) on.app->player.Play(a.songs, 0);
  return on.Until([&] { return on.app->player.Loaded() && on.app->player.DisplayTime() > 0.05; });
}
std::vector<S> Queued(Stage& on) { std::vector<S> out; for (const auto& item : on.app->player.Queue()) out.push_back(item.song.title); return out; }
} // namespace

TEST(ui_player, TheBarFollowsAndDrivesThePlayer) {
  Stage on;
  CHECK(on.Shows("Not playing"));
  CHECK(!on.Has("next") && !on.Has("play"));
  REQUIRE(Start(on));
  CHECK(on.Shows("The Tidewater Trio"));
  on.Press("play");
  CHECK(!on.app->player.ShowPlaying());
  on.Press("play");
  CHECK(on.app->player.ShowPlaying());
  on.Press("next");
  CHECK_EQ(on.app->player.Current()->title, S("Slow Ferry"));
  on.Press("shuffle");
  CHECK(on.app->player.Shuffle());
  on.Press("repeat");
  on.Press("repeat");
  CHECK(on.app->player.Repeat() == Player::RepeatMode::One);
  const ui::Box volume = on.Control("volume");
  on.ClickAt({volume.Right() - 1, volume.Center().y});
  CHECK(on.app->player.Volume() > 0.97f);
  on.Press("mute");
  CHECK(on.app->player.Muted());
  on.ClickAt(volume.Center());
  CHECK(!on.app->player.Muted());
  CHECK(std::abs(on.app->player.Volume() - 0.5f) < 0.03f);
  // Seeking happens as the knob is let go.
  REQUIRE(on.Until([&] { return on.app->player.Loaded(); }));
  on.ClickAt(on.Control("position").Center());
  CHECK(on.Until([&] { return std::abs(on.app->player.DisplayTime() - on.app->player.Duration() / 2) < 1; }));
}

TEST(ui_player, LyricsFollowTheSongAndCanBeClicked) {
  Stage on;
  REQUIRE(Start(on));
  on.Press("lyrics");
  CHECK(on.Shows("Loading lyrics…"));
  on.Picture("lyrics-loading");
  on.web.Lyrics("[00:00.10]Lanterns on the water\n[00:05.00]Paper in the rain\n[00:09.00]Home before the morning", "x");
  REQUIRE(on.UntilSays("Paper in the rain"));
  CHECK(on.Shows("Lyrics · LRCLIB") && on.Shows("Following"));
  on.Picture("lyrics");
  on.Press("follow");
  CHECK(on.Shows("Follow lyrics"));
  on.Click("Home before the morning");
  CHECK(on.Until([&] { return on.app->player.DisplayTime() >= 8.9; }));
  on.Press("lyrics");
  CHECK(!on.Shows("Lyrics · LRCLIB"));
}

TEST(ui_player, LyricsThatArentTimedOrArentThereSaySo) {
  Stage on;
  REQUIRE(Start(on));
  on.web.Fail("lrclib.net");
  on.Press("lyrics");
  REQUIRE(on.UntilSays("Lyrics couldn't be loaded."));
  on.Picture("lyrics-failed");
  on.web.Lyrics("", "One line\nAnother line");
  on.Click("Try again");
  REQUIRE(on.UntilSays("Timed lyrics unavailable"));
  on.Picture("lyrics-plain");
  on.Click("Lyrics by LRCLIB");
  CHECK_EQ(on.opened, (std::vector<S>{"https://lrclib.net"}));
  on.web.Lyrics("", "", true);
  on.Press("next");
  REQUIRE(on.UntilSays("This song has no lyrics."));
  on.Picture("lyrics-instrumental");
  on.web.Answer("lrclib.net/api/get", "{}", 404);
  on.web.Answer("lrclib.net/api/search", "[]");
  on.Press("next");
  CHECK(on.UntilSays("No lyrics found"));
  on.Picture("lyrics-none");
}

TEST(ui_player, TheQueueCanBeReorderedAndTrimmed) {
  Stage on;
  on.app->SetAutoplay(false);
  REQUIRE(Start(on));
  CHECK_EQ(Queued(on), (std::vector<S>{"Slow Ferry", "Track 2", "Track 10", "Track 1"}));
  on.Press("queue");
  CHECK(on.Shows("Now playing") && on.Shows("Next · Playing in order") && on.Shows("Autoplay"));
  on.Picture("queue");
  on.Drag(Stage::Middle(on.Where("Slow Ferry")), {900, on.Where("Track 10").Bottom() + 22});
  CHECK_EQ(Queued(on), (std::vector<S>{"Track 2", "Track 10", "Slow Ferry", "Track 1"}));
  on.RightClick("Track 1");
  CHECK(on.Shows("Play now") && on.Shows("Move to next"));
  on.Picture("queue-menu");
  on.Click("Move to next");
  CHECK_EQ(Queued(on), (std::vector<S>{"Track 1", "Track 2", "Track 10", "Slow Ferry"}));
  on.RightClick("Track 2");
  on.Click("Remove from queue");
  on.Click("Track 10");
  CHECK_EQ(on.app->player.Current()->title, S("Track 10"));
  CHECK_EQ(Queued(on), (std::vector<S>{"Slow Ferry"}));
  on.Press("next");
  CHECK(on.Shows("Nothing queued. Play a list, or right-click a song."));
  on.Press("autoplay");
  CHECK(on.app->autoplay.Enabled());
}

TEST(ui_player, TheFullPlayerCoversEverythingUntilItIsClosed) {
  Stage on;
  REQUIRE(Start(on));
  on.web.Lyrics("[00:00.10]Lanterns on the water\n[00:05.00]Paper in the rain\n[00:09.00]Home before the morning", "x");
  on.Press("cover", -1); // the player bar's
  REQUIRE(on.Shell().fullPlayerOpen);
  REQUIRE(on.UntilSays("Paper in the rain"));
  CHECK(!on.Shows("Recently Played")); // nothing of the page is under it
  CHECK(!on.Has("new playlist"));
  on.Picture("full-player");
  on.Press("Next song");
  CHECK_EQ(on.app->player.Current()->title, S("Slow Ferry"));
  on.Press("like");
  CHECK(on.app->IsLiked(*on.app->player.Current()));
  on.Press("up next");
  CHECK(on.Shows("Track 2"));
  on.Picture("full-player-queue");
  on.Press("close");
  on.Rest(0.5);
  CHECK(!on.Shell().fullPlayerOpen && on.Shows("Recently Played"));
}

TEST(ui_player, ASongThatCantPlaySaysSoForAWhile) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.app->player.Play({Elsewhere(9004, "Not Here")}, 0);
  on.Frame(2);
  REQUIRE(!on.app->player.Error().empty());
  CHECK(on.Shows(on.app->player.Error()));
  on.Picture("notice-error");
  on.Rest(6.5);
  CHECK(!on.Shows(on.app->player.Error()));
}

// --- Settings ---

TEST(ui_settings, SettingsOpenFromTheAccountMenu) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Press("open"); // the picture in Home's header comes first
  if (!on.Says("Signed in as")) on.Key(ImGuiKey_Escape);
  REQUIRE(on.Shows("Signed in as " + S(stage::kEmail)));
  on.Picture("account-menu");
  on.Click("Settings…");
  REQUIRE(on.Shows("Settings"));
  CHECK(on.Shows(stage::kEmail) && on.Shows("0 playlists · Synced"));
  on.Picture("settings");
  on.Press("autoplay");
  CHECK(!on.app->settings.autoplay);
  on.Key(ImGuiKey_Escape);
  on.Rest(0.5);
  CHECK(!on.Ui().settingsOpen);
}

TEST(ui_settings, TheAccentColoursTheWholeApp) {
  Stage on;
  on.Ui().settingsOpen = true;
  on.Frame(3);
  CHECK_EQ(ui::Accent(), IM_COL32_WHITE);
  int count = 0;
  for (const look::Accent& accent : look::kAccents) if (on.Has(accent.id)) ++count;
  CHECK_EQ(count, 8);
  on.Press("purple");
  CHECK_EQ(on.app->settings.accent, S("purple"));
  CHECK(ui::Accent() != IM_COL32_WHITE);
  on.app->SaveSettingsNow();
  CHECK_EQ(LoadSettings().accent, S("purple"));
}

TEST(ui_settings, TheMusicServerIsTestedAndSaved) {
  Stage on({.server = false});
  on.Ui().settingsOpen = true;
  on.Frame(3);
  on.Wheel({590, 500}, -6);
  on.Rest(0.6);
  CHECK(!on.Has("test"));
  on.Press("Home address");
  on.Type(on.music.Url());
  on.Press("API key");
  on.Type("not-the-key");
  REQUIRE(on.Has("test"));
  on.Press("test");
  REQUIRE(on.UntilSays("At home: "));
  on.Picture("settings-server");
  CHECK(!on.Says("At home: Connected"));
  on.Press("API key");
  on.Key(ImGuiKey_A, ImGuiMod_Ctrl);
  on.Type(on.music.key);
  on.Press("test");
  REQUIRE(on.UntilSays("Connected"));
  on.Picture("settings-server-connected");
  on.Key(ImGuiKey_Escape);
  on.Key(ImGuiKey_Escape);
  on.Rest(0.5);
  CHECK(!on.Ui().settingsOpen);
  CHECK_EQ(on.app->settings.libraryServer, on.music.Url());
  CHECK_EQ(secrets::Get(secrets::kLibraryApiKey).value_or(""), on.music.key);
  CHECK(on.SongsArrived());
}

TEST(ui_settings, WhatWasHiddenCanBeShownAgain) {
  Stage on;
  REQUIRE(on.SongsArrived());
  const Chart chart(on);
  on.app->NotInterested(chart.songs[0]);
  on.app->NotInterestedInArtistOf(chart.songs[4]);
  on.Ui().settingsOpen = true;
  on.Frame(3);
  CHECK(on.Shows("Hidden from recommendations (2)"));
  on.Press("hidden");
  on.Picture("settings-hidden");
  CHECK_EQ(on.Count("Show again"), 2);
  on.Click("Show again");
  on.Click("Show again");
  CHECK(on.Shows("Nothing hidden. Use Not interested in a song's menu to leave a song or artist out."));
}

TEST(ui_settings, SigningOutAsksFirst) {
  Stage on;
  on.Ui().settingsOpen = true;
  on.Frame(3);
  on.Press("sign out");
  CHECK(on.Shows("Sign out of som?") && on.Shows("Your playlists stay in your account."));
  on.Press("cancel");
  CHECK(on.app->account.GetState() == Account::State::SignedIn);
  on.Press("sign out");
  on.Press("commit");
  CHECK(on.UntilSays("Sign in to pick up where you left off."));
}

// --- The window ---

// --- Shortcuts and the menu ---

namespace {
constexpr ImGuiKey kCtrl = ImGuiMod_Ctrl, kAlt = ImGuiMod_Alt, kCtrlShift = (ImGuiKey)(ImGuiMod_Ctrl | ImGuiMod_Shift);
}

TEST(ui_keys, EverySectionHasItsNumber) {
  Stage on;
  using Kind = Section;
  const Kind order[] = {Kind::Home, Kind::Explore, Kind::Search, Kind::Liked, Kind::Recent, Kind::Albums, Kind::Artists};
  for (int i = 6; i >= 0; --i) {
    on.Key((ImGuiKey)(ImGuiKey_1 + i), kCtrl);
    CHECK(on.Shell().Current().kind == order[i]);
  }
}

TEST(ui_keys, SearchTakesWhatIsTypedNext) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Key(ImGuiKey_F, kCtrl);
  CHECK(on.Shell().Current().kind == Section::Search);
  on.Type("quill l ");
  CHECK_EQ(on.window->GetPage().search, S("quill l "));
  // Again: all of it is selected, to be typed over.
  on.Key(ImGuiKey_F, kCtrl);
  on.Type("x");
  CHECK_EQ(on.window->GetPage().search, S("x"));
  on.Key(ImGuiKey_Escape);
  CHECK_EQ(on.window->GetPage().search, S(""));
}

TEST(ui_keys, ThePlayerHasKeys) {
  Stage on;
  Player& player = on.app->player;
  on.Key(ImGuiKey_Space); // nothing to play
  CHECK(!player.ShowPlaying());
  REQUIRE(Start(on));
  on.Key(ImGuiKey_Space);
  CHECK(!player.ShowPlaying());
  on.Key(ImGuiKey_RightArrow);
  CHECK(std::abs(player.DisplayTime() - 5) < 0.5);
  on.Key(ImGuiKey_LeftArrow);
  CHECK(player.DisplayTime() < 0.6);
  const S first = player.Current()->title;
  on.Key(ImGuiKey_RightArrow, kCtrl);
  CHECK(player.Current()->title != first);
  on.Key(ImGuiKey_LeftArrow, kCtrl);
  CHECK_EQ(player.Current()->title, first);
  const float volume = player.Volume();
  on.Key(ImGuiKey_DownArrow, kCtrl);
  CHECK(std::abs(player.Volume() - (volume - 0.05f)) < 0.001f);
  on.Key(ImGuiKey_UpArrow, kCtrl);
  CHECK(std::abs(player.Volume() - volume) < 0.001f);
  on.Key(ImGuiKey_DownArrow, kCtrlShift);
  CHECK(player.Muted());
  on.Key(ImGuiKey_L);
  CHECK(on.app->IsLiked(*player.Current()));
  on.Key(ImGuiKey_L, kCtrl);
  CHECK(!on.app->IsLiked(*player.Current()));
  on.Key(ImGuiKey_S, kCtrlShift);
  CHECK(player.Shuffle());
  on.Key(ImGuiKey_R, kCtrlShift);
  CHECK(player.Repeat() == Player::RepeatMode::All);
}

TEST(ui_keys, PanelsAndTheFullPlayerOpenAndClose) {
  Stage on;
  som::Shell& shell = on.Shell();
  on.Key(ImGuiKey_F, kCtrlShift); // nothing to show in it
  CHECK(!shell.fullPlayerOpen);
  REQUIRE(Start(on));
  on.Key(ImGuiKey_L, kCtrlShift);
  CHECK(shell.panelOpen && shell.panel == som::Shell::Panel::Lyrics);
  on.Key(ImGuiKey_U, kCtrlShift);
  CHECK(shell.panelOpen && shell.panel == som::Shell::Panel::Queue);
  on.Key(ImGuiKey_F, kCtrlShift);
  CHECK(shell.fullPlayerOpen);
  // What is on its right, not the panel under it.
  on.Key(ImGuiKey_U, kCtrlShift);
  CHECK(shell.fullPlayerQueue && shell.panel == som::Shell::Panel::Queue && shell.panelOpen);
  on.Key(ImGuiKey_L, kCtrlShift);
  CHECK(!shell.fullPlayerQueue);
  on.Key(ImGuiKey_Escape); // one at a time
  CHECK(!shell.fullPlayerOpen && shell.panelOpen);
  on.Key(ImGuiKey_Escape);
  CHECK(!shell.panelOpen);
  // Going somewhere closes what would cover it.
  on.Key(ImGuiKey_F, kCtrlShift);
  on.Key(ImGuiKey_6, kCtrl);
  CHECK(!shell.fullPlayerOpen && shell.Current().kind == Section::Albums);
}

TEST(ui_keys, NothingFiresWhileTyping) {
  Stage on;
  REQUIRE(Start(on));
  Player& player = on.app->player;
  const S title = player.Current()->title;
  on.Key(ImGuiKey_L, kCtrlShift);
  on.Key(ImGuiKey_F, kCtrl);
  on.Type("l");
  for (const ImGuiKey key : {ImGuiKey_Space, ImGuiKey_L, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_F11}) on.Key(key);
  for (const ImGuiKey key : {ImGuiKey_L, ImGuiKey_N, ImGuiKey_1, ImGuiKey_RightArrow, ImGuiKey_LeftArrow, ImGuiKey_UpArrow, ImGuiKey_Comma}) on.Key(key, kCtrl);
  for (const ImGuiKey key : {ImGuiKey_S, ImGuiKey_R, ImGuiKey_U, ImGuiKey_F, ImGuiKey_DownArrow, ImGuiKey_LeftArrow}) on.Key(key, kCtrlShift);
  on.Key(ImGuiKey_LeftArrow, kAlt);
  CHECK(player.ShowPlaying() && player.Current()->title == title && !on.app->IsLiked(*player.Current()));
  CHECK(!player.Shuffle() && player.Repeat() == Player::RepeatMode::Off && !player.Muted());
  CHECK(on.Shell().Current().kind == Section::Search && !on.Shell().fullPlayerOpen && on.Shell().panel == som::Shell::Panel::Lyrics);
  CHECK(!on.Ui().dialogs.IsOpen() && !on.Ui().settingsOpen && !on.Ui().host.fullScreen);
  // Esc still does.
  CHECK(on.Shell().panelOpen);
  on.Key(ImGuiKey_Escape);
  CHECK(!on.Shell().panelOpen);
  on.Key(ImGuiKey_Space); // and now nothing is being typed
  CHECK(!player.ShowPlaying());
}

TEST(ui_keys, AltGrTypesRatherThanCommands) {
  Stage on;
  REQUIRE(Start(on));
  const ImGuiKey altGr = (ImGuiKey)(ImGuiMod_Ctrl | ImGuiMod_Alt);
  for (const ImGuiKey key : {ImGuiKey_L, ImGuiKey_F, ImGuiKey_N, ImGuiKey_2, ImGuiKey_Comma, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_Space}) on.Key(key, altGr);
  CHECK(on.app->player.ShowPlaying() && !on.app->IsLiked(*on.app->player.Current()));
  CHECK(on.Shell().Current().kind == Section::Home && !on.Ui().dialogs.IsOpen() && !on.Ui().settingsOpen);
}

TEST(ui_keys, BackAndForwardByKeyAndMouse) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Key(ImGuiKey_6, kCtrl);
  on.Ui().Go(Route::Decade(1960));
  on.Frame(2);
  on.Key(ImGuiKey_LeftArrow, kAlt);
  CHECK(on.Shell().Path().empty() && on.Shell().CanGoForward());
  on.Key(ImGuiKey_RightArrow, kAlt);
  CHECK_EQ(on.Shell().Path().size(), 1u);
  on.ClickAt({600, 400}, 3); // the side buttons
  CHECK(on.Shell().Path().empty());
  on.ClickAt({600, 400}, 4);
  CHECK_EQ(on.Shell().Path().size(), 1u);
}

TEST(ui_keys, F11FillsTheScreenWithThePlayer) {
  Stage on;
  on.Key(ImGuiKey_F11); // nothing plays: only the window
  CHECK(on.Ui().host.fullScreen && !on.Shell().fullPlayerOpen);
  on.Key(ImGuiKey_F11);
  CHECK(!on.Ui().host.fullScreen);
  REQUIRE(Start(on));
  on.Key(ImGuiKey_F11);
  CHECK(on.Ui().host.fullScreen && on.Shell().fullPlayerOpen);
  on.Key(ImGuiKey_Escape);
  CHECK(!on.Ui().host.fullScreen && !on.Shell().fullPlayerOpen);
  on.Key(ImGuiKey_F11);
  on.Key(ImGuiKey_F11);
  CHECK(!on.Ui().host.fullScreen && !on.Shell().fullPlayerOpen);
}

TEST(ui_keys, SettingsAndNewPlaylist) {
  Stage on;
  REQUIRE(Start(on));
  on.Key(ImGuiKey_Comma, kCtrl);
  REQUIRE(on.Ui().settingsOpen);
  on.Key(ImGuiKey_2, kCtrl); // the page is covered
  CHECK(on.Shell().Current().kind == Section::Home);
  on.Key(ImGuiKey_Space); // but the music can still be stopped
  CHECK(!on.app->player.ShowPlaying());
  on.Key(ImGuiKey_Escape);
  CHECK(!on.Ui().settingsOpen);
  on.Key(ImGuiKey_N, kCtrl);
  REQUIRE(on.Ui().dialogs.IsOpen());
  on.Type("Night drive");
  on.Key(ImGuiKey_Enter);
  REQUIRE(on.app->playlists.Playlists().size() == 1);
  CHECK_EQ(on.app->playlists.Playlists()[0].name, S("Night drive"));
}

TEST(ui_keys, TheMenuShowsWhatTheKeysDo) {
  Stage on;
  REQUIRE(Start(on));
  on.Press("menu");
  REQUIRE(on.Ui().menus.IsOpen());
  for (const char* words : {"New Playlist", "Ctrl+N", "Search", "Ctrl+F", "View", "Playback", "Settings…", "Ctrl+,"}) if (!on.Shows(words)) test::Fail(__FILE__, __LINE__, S(words) + " isn't in the menu");
  on.Click("Playback");
  on.Frame(2);
  for (const char* words : {"Pause", "Space", "Next Song", "Ctrl+→", "Previous Song", "Ctrl+←", "Skip Forward 5 Seconds", "→", "Skip Back 5 Seconds", "←", "Like Song", "Ctrl+L", "Shuffle",
                            "Ctrl+Shift+S", "Repeat: Off", "Ctrl+Shift+R", "Volume Up", "Ctrl+↑", "Volume Down", "Ctrl+↓", "Mute", "Ctrl+Shift+↓"})
    if (!on.Shows(words)) test::Fail(__FILE__, __LINE__, S(words) + " isn't in the menu");
  on.Picture("menu-playback");
  on.Click("Repeat: Off");
  CHECK(on.app->player.Repeat() == Player::RepeatMode::All && !on.Ui().menus.IsOpen());
  on.Press("menu");
  on.Click("View");
  on.Frame(2);
  for (const char* words : {"Ctrl+1", "Ctrl+7", "Ctrl+Shift+L", "Full Player", "Ctrl+Shift+F", "Up Next", "Ctrl+Shift+U", "Back", "Alt+←", "Enter Full Screen", "F11"})
    if (!on.Shows(words)) test::Fail(__FILE__, __LINE__, S(words) + " isn't in the menu");
  on.Picture("menu-view");
  on.Click("Artists");
  CHECK(on.Shell().Current().kind == Section::Artists);
  // It is there with the sidebar hidden too.
  on.Press("sidebar");
  on.Rest(0.4);
  on.Press("menu");
  CHECK(on.Ui().menus.IsOpen());
  on.Picture("menu");
}

TEST(ui_window, ItsButtonsAndItsBar) {
  Stage on;
  on.Press("minimize");
  on.Press("maximize");
  on.Press("close");
  CHECK_EQ(on.minimized, 1);
  CHECK_EQ(on.maximized, 1);
  CHECK_EQ(on.closed, 1);
  // It is dragged by the bar along the top, except where something can be pressed.
  const ui::Window::Grip& grip = on.window->GetGrip();
  const auto drags = [&](ImVec2 p) { return grip.band.Contains(p) && std::ranges::none_of(grip.holes, [&](const ui::Box& hole) { return hole.Contains(p); }); };
  CHECK(drags({600, 20}));
  CHECK(!drags({600, 300}));
  CHECK(!drags(on.Control("sidebar").Center()));
}

TEST(ui_window, TheSidebarCanBeHidden) {
  Stage on;
  CHECK(on.Shows("Recently Played"));
  on.Press("sidebar");
  on.Rest(0.4);
  CHECK(!on.Has("new playlist"));
  on.Picture("no-sidebar");
  on.Press("sidebar");
  on.Rest(0.4);
  CHECK(on.Has("new playlist"));
}

TEST(ui_window, NothingAsksForFramesWhileNothingMoves) {
  Stage on;
  REQUIRE(on.SongsArrived());
  on.Shell().Show(Section::Albums);
  on.Rest(2);
  // Only what is timed: never at once, as something moving would.
  CHECK(ui::NextFrameIn() < 0 || ui::NextFrameIn() > 0.2);
}

// --- Every screen, at the smallest and the usual window size, at 100% and 150% ---

namespace {

// The words that are som's own must never be cut short, whatever the window's size. Names of songs, albums,
// artists and playlists may be.
void NothingIsCutShort(Stage& on, const S& screen) {
  std::vector<S> names{"Nobody Here", "Nowhere Song", "Night drive", stage::kEmail};
  for (const auto& t : fake::Library()) names.insert(names.end(), {t.title, t.artist, t.album});
  for (const type::Said& said : on.Said())
    if (said.cut && std::ranges::none_of(names, [&](const S& name) { return said.text.find(name) != S::npos; }))
      test::Fail(__FILE__, __LINE__, screen + " cuts \"" + said.text + "\" short");
}

void EveryScreen(int width, int height, float scale, const S& name) {
  Stage on({.width = width, .height = height, .scale = scale});
  REQUIRE(on.SongsArrived());
  const Chart chart(on);
  on.web.Fail("rss/topsongs");
  on.web.Search(chart.songs, chart.albums, {{710, "Mara Quill", "Rock"}});
  on.web.Lyrics("[00:00.10]Lanterns on the water\n[00:05.00]Paper in the rain\n[00:09.00]Home before the morning", "x");
  std::vector<Song> songs = on.FromCatalog("Glass Highway", 71);
  on.web.Answer("&id=71", stage::Web::Json(songs, {stage::AlbumOf(songs[0])}));
  on.web.Artist(710, "Mara Quill", songs, {stage::AlbumOf(songs[0])});
  for (const Song& song : chart.songs) on.app->library.AddRecent(song);
  on.app->ToggleLike(songs[1]);
  on.app->playlists.Create("Night drive", "For the way home, when the roads are empty.", chart.songs);
  const Uuid playlist = on.app->playlists.Playlists()[0].id;
  on.app->playlists.Create("Empty", "", {});
  for (const ServerAlbum& a : on.app->serverIndex.Albums()) if (a.title == "Paper Lanterns") on.app->player.Play(a.songs, 0);
  REQUIRE(on.Until([&] { return on.app->player.Loaded(); }));
  int number = 0;
  const auto look = [&](const S& screen) {
    on.Frame(2);
    NothingIsCutShort(on, screen);
    char order[8];
    snprintf(order, sizeof order, "%02d-", ++number);
    on.Picture(name + "-" + order + screen);
  };
  // Down each page, a window at a time.
  const auto pages = [&](const S& screen) {
    look(screen);
    for (int i = 2; i <= 4; ++i) {
      const S before = on.Everything();
      on.Wheel({(float)width * scale * 0.6f, (float)height * scale * 0.5f}, -(float)height / 150);
      on.Rest(0.1);
      if (on.Everything() == before) return;
      look(screen + "-" + std::to_string(i));
    }
  };
  REQUIRE(on.UntilSays("For you"));
  pages("home");
  for (const char* chip : {"Discover", "Genres", "Albums", "Artists", "Library"}) {
    on.Shell().Show(Section::Explore); // Home afresh, from its top
    on.Frame();
    on.Shell().Show(Section::Home);
    on.Frame(2);
    on.Click(chip, 0);
    look(S("home-") + chip);
  }
  for (const Section section : {Section::Explore, Section::Liked, Section::Recent, Section::Albums, Section::Artists}) {
    on.Shell().Show(section);
    pages(on.Shell().Current().Title());
  }
  on.Shell().Show(Section::Search);
  look("Search");
  on.Press("search");
  on.Type("glass");
  REQUIRE(on.UntilSays("TOP RESULT"));
  pages("Search-results");
  on.Shell().Show(Shell::Section::Of(playlist));
  pages("playlist");
  const std::pair<const char*, Route> routes[] = {
    {"genre", Route::Genre(on.app->serverIndex.Genres()[0].id)}, {"decade", Route::Decade(1960)}, {"playlists", {Route::Kind::Playlists}},
    {"server-album", Route::Album(on.app->serverIndex.Albums()[0].id)}, {"server-artist", Route::Artist(on.app->serverIndex.Artists()[0].id)},
    {"catalog-album", Route::Album(71)}, {"catalog-artist", Route::Artist(710)}};
  on.Shell().Show(Section::Home);
  for (const auto& [title, route] : routes) {
    on.Ui().Go(route);
    pages(title);
    on.Shell().Back();
  }
  on.Shell().Toggle(Shell::Panel::Lyrics);
  REQUIRE(on.UntilSays("Paper in the rain"));
  look("panel-lyrics");
  on.Shell().Toggle(Shell::Panel::Queue);
  look("panel-queue");
  on.Shell().panelOpen = false;
  on.Shell().fullPlayerOpen = true;
  REQUIRE(on.UntilSays("Paper in the rain"));
  look("full-lyrics");
  on.Press("up next");
  look("full-queue");
  on.Shell().fullPlayerOpen = false;
  on.Ui().settingsOpen = true;
  on.Frame();
  for (int i = 1; i <= 6; ++i) {
    const S before = on.Everything();
    look("settings-" + std::to_string(i));
    on.Wheel({(float)width * scale / 2, (float)height * scale / 2}, -(float)height / 150);
    on.Rest(0.1);
    if (on.Everything() == before) break;
  }
  on.Ui().settingsOpen = false;
  on.Ui().dialogs.NewPlaylist(songs);
  look("dialog-new");
  on.Ui().dialogs.DeletePlaylist(*on.app, playlist);
  look("dialog-delete");
  on.Ui().dialogs.Close();
  test::Wait(on.app->SignOut());
  look("sign-in");
  on.Click("Create account", 0);
  look("create-account");
}

} // namespace

TEST(ui_screens, UsualSize) { EveryScreen(1180, 780, 1, "usual"); }
TEST(ui_screens, UsualSizeAt150Percent) { EveryScreen(1180, 780, 1.5f, "usual-150"); }
TEST(ui_screens, SmallestSize) { EveryScreen(880, 580, 1, "smallest"); }
TEST(ui_screens, SmallestSizeAt150Percent) { EveryScreen(880, 580, 1.5f, "smallest-150"); }
