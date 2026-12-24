// The window's sections, the pages opened in them, and the side panel.
#include "test.h"
#include "playlist_store.h"
#include "shell.h"

using namespace som;
using Kind = Shell::Section::Kind;

TEST(shell, EachSectionKeepsItsOwnPages) {
  Shell shell;
  CHECK(shell.Current().kind == Kind::Home);
  shell.Push(Route::Album(1));
  shell.Show(Kind::Explore);
  CHECK(shell.Path().empty());
  shell.Push(Route::Artist(2));
  shell.Show(Kind::Home);
  CHECK(shell.Path() == std::vector{Route::Album(1)});
  shell.Show(Kind::Explore);
  CHECK(shell.Path() == std::vector{Route::Artist(2)});
}

TEST(shell, OpeningTheSameSectionAgainChangesNothing) {
  Shell shell;
  shell.Push(Route::Album(1));
  shell.Back();
  const int visit = shell.Visit();
  shell.Show(Kind::Home);
  CHECK_EQ(shell.Visit(), visit);
  CHECK(shell.CanGoForward());
}

TEST(shell, BackAndForwardRetraceThePages) {
  Shell shell;
  CHECK(!shell.CanGoBack());
  shell.Back(); // nowhere to go
  shell.Push(Route::Album(1));
  shell.Push(Route::Artist(2));
  shell.Push(Route::Album(3));
  shell.Back();
  shell.Back();
  CHECK(shell.Path() == std::vector{Route::Album(1)});
  shell.Forward();
  CHECK(shell.Path() == (std::vector{Route::Album(1), Route::Artist(2)}));
  shell.Forward();
  CHECK(shell.Path() == (std::vector{Route::Album(1), Route::Artist(2), Route::Album(3)}));
  CHECK(!shell.CanGoForward());
  shell.Forward();
  CHECK_EQ(shell.Path().size(), 3u);
}

TEST(shell, ANewPageOrSectionForgetsWhatWasAhead) {
  Shell shell;
  shell.Push(Route::Album(1));
  shell.Back();
  CHECK(shell.CanGoForward());
  shell.Push(Route::Album(2));
  CHECK(!shell.CanGoForward());
  shell.Back();
  CHECK(shell.CanGoForward());
  shell.Show(Kind::Search);
  CHECK(!shell.CanGoForward());
  shell.Show(Kind::Home);
  CHECK(!shell.CanGoForward());
}

TEST(shell, APanelOpensSwitchesAndCloses) {
  Shell shell;
  shell.Toggle(Shell::Panel::Lyrics);
  CHECK(shell.panelOpen);
  shell.Toggle(Shell::Panel::Queue);
  CHECK(shell.panelOpen);
  CHECK(shell.panel == Shell::Panel::Queue);
  shell.Toggle(Shell::Panel::Queue);
  CHECK(!shell.panelOpen);
}

namespace {
// An account whose playlists can be read, and changed from another device.
struct Elsewhere : PlaylistRemote {
  std::vector<Playlist> playlists;
  async::Promise<int> readable;
  Task<Result<std::vector<Playlist>, PlaylistSyncError>> Fetch() override {
    co_await readable.GetTask();
    co_return playlists;
  }
  Task<Result<void, PlaylistSyncError>> Send(PlaylistChange) override { co_return Result<void, PlaylistSyncError>(); }
};
}

TEST(shell, APlaylistDeletedOnAnotherDeviceClosesItsSection) {
  const auto account = std::make_shared<Elsewhere>();
  account->playlists.push_back({Uuid::New(), "Night drive"});
  const Uuid id = account->playlists[0].id;
  PlaylistStore store;
  store.Open(account, L"");
  Shell shell;
  shell.Show(Shell::Section::Of(id));
  shell.PlaylistsChanged(store); // not read yet, so it may still arrive
  CHECK(shell.Current() == Shell::Section::Of(id));
  account->readable.Resolve(1);
  REQUIRE(test::Until([&] { return store.IsLoaded(); }));
  shell.PlaylistsChanged(store);
  CHECK(shell.Current() == Shell::Section::Of(id));
  account->playlists.clear();
  test::Wait(store.Refresh());
  shell.PlaylistsChanged(store);
  CHECK(shell.Current().kind == Kind::Home);
}
