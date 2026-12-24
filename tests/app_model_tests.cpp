// The app's parts wired together: who is signed in, whose playlists are open and what is kept.
#include "test.h"
#include <filesystem>
#include "app_model.h"
#include "fake_account.h"
#include "fake_speakers.h"
#include "files.h"
#include "fake_subsonic.h"
#include "secrets.h"
#include "util.h"

using namespace som;
using S = std::string;

namespace {

const S kEmail = "listener@example.com";

std::unique_ptr<AppModel> Launch(const fake::AccountServer& accounts) {
  AppModel::Outside outside;
  outside.watchNetwork = false;
  outside.speakers = [] { return std::make_unique<fake::Speakers>(std::make_shared<fake::Heard>()); };
  outside.music = [](net::Request, CancelToken) { return async::Promise<net::Response>().GetTask(); }; // never answers
  outside.project = SupabaseConfig{accounts.Url(), "sb_publishable_fake"};
  auto app = std::make_unique<AppModel>(std::move(outside));
  app->musicServer.SetConfig(fixtures::ServerConfig());
  app->serverIndex.SettingsChanged();
  return app;
}
bool SignIn(AppModel& app, const S& email = kEmail) { return (bool)test::Wait(app.account.SignIn(email, "a-long-password")); }
bool Synced(AppModel& app) { return test::Until([&] { return app.playlists.GetSync() == PlaylistStore::Sync::Idle && app.playlists.UnsentCount() == 0; }); }
std::wstring PlaylistsFile(const S& email) { return files::Roaming() + L"\\accounts\\" + Widen(fake::AccountServer::UserId(email)) + L"\\playlists.json"; }
Song Track(int64_t id, const S& title) { Song s; s.id = id; s.title = title; s.artist = "Someone"; s.durationMs = 200000; return s; }

} // namespace

TEST(app, SigningInOpensThatPersonsPlaylistsAndSigningOutClosesThem) {
  test::NewProfile();
  fake::AccountServer accounts;
  accounts.AddPlaylist(kEmail, "11111111-2222-4333-8444-555555555555", "From the iPhone");
  accounts.AddPlaylist("someone.else@example.com", "11111111-2222-4333-8444-666666666666", "Not yours");
  auto app = Launch(accounts);
  CHECK(app->account.GetState() == Account::State::SignedOut);
  CHECK(!app->playlists.IsOpen());
  REQUIRE(SignIn(*app));
  CHECK_EQ(app->settings.email, kEmail);
  CHECK(app->playlists.IsOpen());
  REQUIRE(test::Until([&] { return app->playlists.Playlists().size() == 1; }));
  CHECK_EQ(app->playlists.Playlists()[0].name, S("From the iPhone"));

  app->player.Play({Track(1, "One"), Track(2, "Two")}, 0);
  CHECK(app->player.ShowPlaying());
  test::Wait(app->SignOut());
  CHECK(app->account.GetState() == Account::State::SignedOut);
  CHECK(!app->player.ShowPlaying());
  CHECK(!app->playlists.IsOpen());
  CHECK(app->playlists.Playlists().empty());
  CHECK(!secrets::Get(secrets::kAccountSession).has_value());
  CHECK_EQ(app->account.RememberedEmail(), kEmail); // to fill in the form next time
}

TEST(app, ASavedSessionSurvivesARestartEvenOffline) {
  test::NewProfile();
  fake::AccountServer accounts;
  {
    auto app = Launch(accounts);
    REQUIRE(SignIn(*app));
    app->playlists.Create("Night drive", "", {Track(7, "Slow Ferry")});
    REQUIRE(Synced(*app));
    CHECK_EQ(accounts.PlaylistNames(kEmail), (std::vector<S>{"Night drive"}));
  }
  CHECK(std::filesystem::exists(PlaylistsFile(kEmail)));
  accounts.Stop();
  auto app = Launch(accounts);
  REQUIRE(app->account.User() != nullptr);
  CHECK_EQ(app->account.User()->email, kEmail);
  REQUIRE(test::Until([&] { return app->playlists.Playlists().size() == 1; }));
  CHECK_EQ(app->playlists.Playlists()[0].entries[0].song.title, S("Slow Ferry"));
  CHECK(test::Until([&] { return app->playlists.GetSync() == PlaylistStore::Sync::Offline; }));
  CHECK(app->account.User() != nullptr);
}

TEST(app, EachAccountKeepsItsOwnPlaylistsOnThisPC) {
  test::NewProfile();
  fake::AccountServer accounts;
  auto app = Launch(accounts);
  REQUIRE(SignIn(*app));
  app->playlists.Create("Mine", "", {});
  REQUIRE(Synced(*app));
  test::Wait(app->SignOut());
  REQUIRE(SignIn(*app, "other@example.com"));
  CHECK(app->playlists.Playlists().empty());
  app->playlists.Create("Theirs", "", {});
  REQUIRE(Synced(*app));
  test::Wait(app->SignOut());
  REQUIRE(SignIn(*app));
  REQUIRE(test::Until([&] { return app->playlists.Playlists().size() == 1; }));
  CHECK_EQ(app->playlists.Playlists()[0].name, S("Mine"));
  CHECK(PlaylistsFile(kEmail) != PlaylistsFile("other@example.com"));
}

TEST(app, AddingToAPlaylistSaysWhatHappened) {
  test::NewProfile();
  fake::AccountServer accounts;
  auto app = Launch(accounts);
  REQUIRE(SignIn(*app));
  const auto created = app->playlists.Create("Night drive", "", {});
  REQUIRE(created.has_value());
  const auto add = [&](std::vector<Song> songs) { app->AddToPlaylist(songs, *created); return app->GetNotice().message; };
  CHECK_EQ(add({Track(1, "One")}), S("Added to Night drive"));
  CHECK_EQ(add({Track(1, "One")}), S("Already in Night drive"));
  CHECK_EQ(add({Track(1, "One"), Track(2, "Two"), Track(3, "Three")}), S("Added 2 songs to Night drive"));
  CHECK_EQ(add({Track(1, "One"), Track(3, "Three")}), S("Those songs are already in Night drive"));
  CHECK_EQ(app->GetNotice().serial, 4);
}

TEST(app, GoingAwayWhilePlaylistsAreBeingReadIsSafe) {
  test::NewProfile();
  fake::AccountServer accounts;
  auto app = Launch(accounts);
  REQUIRE(SignIn(*app)); // the first read is on its way now
  app.reset();
  test::Until([] { return false; }, 0.3); // its answer arrives, with more to ask for
}

TEST(app, ASessionTheServerNoLongerAcceptsEndsWithAReason) {
  test::NewProfile();
  fake::AccountServer accounts;
  accounts.tokenSeconds = 1; // stale at once, so the next launch refreshes it
  { auto app = Launch(accounts); REQUIRE(SignIn(*app)); }
  accounts.endSessions = true;
  auto app = Launch(accounts);
  CHECK(app->account.User() != nullptr);
  REQUIRE(test::Until([&] { return app->account.User() == nullptr; }));
  CHECK_EQ(app->account.Notice(), S("You've been signed out. Sign in again to keep listening."));
  CHECK(!app->playlists.IsOpen());
}

TEST(app, ABuildWithoutAnAccountServiceSaysSo) {
  test::NewProfile();
  AppModel::Outside outside;
  outside.watchNetwork = false;
  outside.speakers = [] { return std::make_unique<fake::Speakers>(std::make_shared<fake::Heard>()); };
  outside.project.reset();
  AppModel app(std::move(outside));
  CHECK(app.account.GetState() == Account::State::Unconfigured);
  CHECK(!app.playlists.IsOpen());
  const auto answer = test::Wait(app.account.SignIn(kEmail, "a-long-password"));
  REQUIRE(!answer);
  CHECK(answer.Error().kind == AccountError::Kind::NotConfigured);
}

TEST(app, NotInterestedDropsTheSongFromAutoplayAndSaysSo) {
  test::NewProfile();
  fake::AccountServer accounts;
  auto app = Launch(accounts);
  app->autoplay.SetEnabled(false);
  app->player.Play({Track(1, "One")}, 0);
  Song two = Track(2, "Two"), three = Track(3, "Three"), four = Track(4, "Four");
  two.artistId = three.artistId = 9;
  app->player.AppendAutoplay({two, three, four});
  app->NotInterested(two);
  CHECK_EQ(app->GetNotice().message, S("You won't get “Two” in recommendations"));
  CHECK_EQ(app->player.Queue().size(), size_t(2));
  app->player.Next(); // autoplay's pick is playing now, so it is skipped
  CHECK_EQ(app->player.Current()->id, int64_t(3));
  app->NotInterestedInArtistOf(three);
  CHECK_EQ(app->GetNotice().message, S("You won't get Someone in recommendations"));
  CHECK_EQ(app->player.Current()->id, int64_t(4));
  CHECK(Blocklist(files::Roaming() + L"\\hidden.json").Blocks(two));
}

TEST(app, WhatWasPlayedIsLoggedAndTheAutoplaySettingIsKept) {
  test::NewProfile();
  fake::AccountServer accounts;
  {
    auto app = Launch(accounts);
    CHECK(app->autoplay.Enabled());
    app->SetAutoplay(false);
    Song liked = Track(5, "Five");
    liked.artistId = 50;
    app->ToggleLike(liked);
    const auto top = app->TopArtists(8);
    REQUIRE(top.size() == 1);
    CHECK(top[0].id == 50 && top[0].name == "Someone");
  }
  CHECK(!Launch(accounts)->autoplay.Enabled());
}
