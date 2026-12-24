#include "test.h"
#include "files.h"
#include "fixtures.h"
#include "json.h"
#include "library.h"
#include "settings.h"

using namespace som;
using fixtures::Ids;
using fixtures::MakeSong;
using Numbers = std::vector<int64_t>;

static std::wstring LibraryFile() { test::NewProfile(); return files::Roaming() + L"\\library.json"; }
static std::string Written(const std::wstring& path) { return files::Read(path).value_or(""); }

TEST(library, MigratesVersionOneAndPersistsAlbumHistory) {
  const auto path = LibraryFile();
  const std::string songs = json::Write(SongsValue({MakeSong(1, 10), MakeSong(2, 10), MakeSong(3, 20)}));
  files::Write(path, "{\"version\":1,\"liked\":[],\"recent\":" + songs + "}");
  MusicLibrary library;
  CHECK_EQ(Ids(library.RecentAlbums()), (Numbers{10, 20}));
  library.AddRecent(MakeSong(4, 20));
  library.ToggleLike(MakeSong(4, 20));
  const MusicLibrary restored;
  CHECK_EQ(Ids(restored.RecentAlbums()), (Numbers{20, 10}));
  CHECK_EQ(restored.Recent().front().id, int64_t(4));
  CHECK(restored.IsLiked(4));
  CHECK_EQ(json::Value::Parse(Written(path))["version"].Int(), int64_t(2));
}

TEST(library, AlbumHistorySurvivesSongHistoryLimit) {
  LibraryFile();
  MusicLibrary library;
  library.AddRecent(MakeSong(1, 1));
  for (int id = 2; id <= 50; ++id) library.AddRecent(MakeSong(id, 2));
  CHECK_EQ(library.Recent().size(), size_t(40));
  CHECK_EQ(Ids(library.RecentAlbums()), (Numbers{2, 1}));
  CHECK_EQ(Ids(MusicLibrary().RecentAlbums()), (Numbers{2, 1}));
  for (int id = 3; id <= 60; ++id) library.AddRecent(MakeSong(id + 100, id));
  CHECK_EQ(library.RecentAlbums().size(), size_t(40));
  CHECK_EQ(library.RecentAlbums().front().id, int64_t(60));
}

TEST(library, RemovingFromRecentKeepsLikesAndPersists) {
  LibraryFile();
  MusicLibrary library;
  library.AddRecent(MakeSong(1, 10));
  library.AddRecent(MakeSong(2, 20));
  library.ToggleLike(MakeSong(1, 10));
  library.RemoveRecent(1);
  library.RemoveRecentAlbum(20);
  CHECK(!library.IsRecent(1) && library.IsRecent(2));
  CHECK_EQ(Ids(library.RecentAlbums()), (Numbers{10}));
  CHECK(MusicLibrary().IsLiked(1));
  library.ClearRecent();
  MusicLibrary restored;
  CHECK(restored.Recent().empty() && restored.RecentAlbums().empty());
  CHECK(restored.IsLiked(1));
  restored.ToggleLike(MakeSong(1, 10));
  CHECK(!restored.IsLiked(1) && restored.Liked().empty());
}

TEST(library, SongsWithoutAnAlbumLeaveTheAlbumHistoryAlone) {
  LibraryFile();
  MusicLibrary library;
  Song loose = MakeSong(1);
  loose.albumId = 0;
  library.AddRecent(loose);
  CHECK(library.IsRecent(1) && library.RecentAlbums().empty());
}

// A file as 0.3.0 wrote it: fields left out when empty, one entry that isn't a song.
TEST(library, KeepsTheLibraryOfOlderVersions) {
  const auto path = LibraryFile();
  files::Write(path, R"({"version":1,"liked":[
{"wrapperType":"track","kind":"song","trackId":1440857781,"trackName":"Hé\u0301llo \"World\"","artistName":"Adele","artistId":262836961,"collectionName":"25","collectionId":1440857780,"trackNumber":1,"discNumber":1,"discCount":1,"trackTimeMillis":295493,"artworkUrl100":"https://is1-ssl.mzstatic.com/a/100x100bb.jpg","trackExplicitness":"explicit"},
{"kind":"podcast","trackId":5,"trackName":"Not a song"}
],"recent":[{"trackId":7,"trackName":"Seven","collectionId":70,"collectionName":"Seventy"}]})");
  MusicLibrary library;
  REQUIRE(library.Liked().size() == 1);
  const som::Song& s = library.Liked()[0];
  CHECK_EQ(s.title, std::string("Hé\xCC\x81llo \"World\""));
  CHECK(s.id == 1440857781 && s.durationMs == 295493 && s.explicit_ && s.discCount == 1);
  CHECK_EQ(Ids(library.RecentAlbums()), (Numbers{70}));
  library.AddRecent(MakeSong(8, 80)); // writing it again loses nothing
  const MusicLibrary again;
  CHECK(again.Liked() == library.Liked() && again.Recent() == library.Recent());
}

TEST(library, ServerSongsKeepTheirExactIds) {
  LibraryFile();
  Song s = MakeSong(INT64_MIN + 1, INT64_MIN + 3);
  s.artistId = -9007199254740993; // one a double can't hold
  s.artwork = "som-server-cover:al-1";
  MusicLibrary().ToggleLike(s);
  const MusicLibrary restored;
  CHECK(restored.IsLiked(INT64_MIN + 1));
  CHECK(restored.Liked().size() == 1 && restored.Liked()[0] == s);
}

TEST(library, AnUnreadableFileIsSetAside) {
  const auto path = LibraryFile();
  files::Write(path, "{\"liked\": [oops");
  MusicLibrary library;
  CHECK(library.Liked().empty());
  library.ToggleLike(MakeSong(1));
  CHECK_EQ(Written(path + L".unreadable"), std::string("{\"liked\": [oops"));
  CHECK(MusicLibrary().IsLiked(1));
}

TEST(settings, StartWithTheMacsDefaults) {
  test::NewProfile();
  const Settings s = LoadSettings();
  CHECK_EQ(s.volume, 0.8f);
  CHECK(s.autoplay && s.autoUpdate);
  CHECK_EQ(s.accent, std::string("white"));
  CHECK(s.libraryServer.empty() && s.libraryAwayServer.empty() && s.email.empty());
}

TEST(settings, SurviveARestart) {
  test::NewProfile();
  Settings s;
  s.volume = 0.25f;
  s.autoplay = false;
  s.accent = "blue";
  s.libraryServer = "http://192.168.1.20:4533";
  s.libraryAwayServer = "https://müsic.example.com";
  s.autoUpdate = false;
  SaveSettings(s);
  const Settings saved = LoadSettings();
  CHECK_EQ(saved.volume, 0.25f);
  CHECK(!saved.autoplay && !saved.autoUpdate);
  CHECK_EQ(saved.accent, std::string("blue"));
  CHECK_EQ(saved.libraryServer, s.libraryServer);
  CHECK_EQ(saved.libraryAwayServer, s.libraryAwayServer);
}

// What 0.3.0 left behind: the volume must survive, and nothing it wrote is thrown away.
TEST(settings, RememberWhereTheWindowWas) {
  test::NewProfile();
  CHECK(!LoadSettings().window);
  Settings s;
  s.window = Settings::Place{-1200, 40, 1024, 700, true}; // on a screen to the left
  SaveSettings(s);
  CHECK(LoadSettings().window == s.window);
  const auto path = files::Roaming() + L"\\settings.ini";
  for (const char* bad : {"", "1,2", "a,b,c,d", "10,10,0,500", "10,10,900,-5"}) {
    files::Write(path, "[window]\r\nplace=" + std::string(bad) + "\r\n");
    CHECK(!LoadSettings().window);
  }
}

TEST(settings, KeepAnOlderVersionsFile) {
  test::NewProfile();
  const auto path = files::Roaming() + L"\\settings.ini";
  files::Write(path, "[player]\r\nvolume=0.350000\r\n[account]\r\nuser=someone\r\n[custom]\r\nkeep=me\r\n");
  Settings s = LoadSettings();
  CHECK_EQ(s.volume, 0.35f);
  CHECK_EQ(s.email, std::string("someone"));
  s.accent = "green";
  SaveSettings(s);
  const std::string text = files::Read(path).value_or("");
  CHECK(text.find("volume=0.350000") != std::string::npos && text.find("[custom]\r\nkeep=me") != std::string::npos);
  CHECK_EQ(LoadSettings().accent, std::string("green"));
}
