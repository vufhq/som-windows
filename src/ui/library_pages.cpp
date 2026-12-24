#include <algorithm>
#include "../text.h"
#include "pages.h"

// Liked Songs and Recently Played, the playlists, and every album and artist on the music server.
namespace som::ui {

using namespace look;
namespace ly = look::layout;

namespace {

// The items with every word of `filter` in one of their names, whatever the capitals and accents.
class Filter {
public:
  explicit Filter(const std::string& filter) {
    const std::string words = text::Normalize(filter);
    for (size_t at = 0; at < words.size();) {
      const size_t end = std::min(words.find(' ', at), words.size());
      if (end > at) words_.push_back(words.substr(at, end - at));
      at = end + 1;
    }
  }
  bool Matches(std::initializer_list<const std::string*> names) const {
    if (words_.empty()) return true;
    std::string all = " ";
    for (const std::string* name : names) all += text::Normalize(*name) + " ";
    return std::ranges::all_of(words_, [&](const std::string& word) { return all.find(word) != std::string::npos; });
  }

private:
  std::vector<std::string> words_;
};

} // namespace

void ServerAlbumsGrid::Draw(Ui& ui, Flow& flow, const std::string& filter) {
  const ServerIndex& server = ui.app.serverIndex;
  if (server.Albums().empty()) return ServerListPending(ui, flow);
  const std::vector<Album>& shown = shown_.Get({server.Revision(), filter}, [&] {
    const Filter matching(filter);
    std::vector<Album> out;
    for (const ServerAlbum& album : server.Albums())
      if (matching.Matches({&album.title, &album.artist})) out.push_back(album.AsAlbum());
    return out;
  });
  if (shown.empty()) EmptyState(flow, Icon::Magnifier, "No matches", "No album or artist on your server has “" + filter + "” in it.");
  else AlbumGrid(ui, flow, rows_, shown);
}

void ServerArtistsList::Draw(Ui& ui, Flow& flow, const std::string& filter) {
  const ServerIndex& server = ui.app.serverIndex;
  if (server.Artists().empty()) return ServerListPending(ui, flow);
  const std::vector<const ServerArtist*>& shown = shown_.Get({server.Revision(), filter}, [&] {
    const Filter matching(filter);
    std::vector<const ServerArtist*> out;
    for (const ServerArtist& artist : server.Artists())
      if (matching.Matches({&artist.name})) out.push_back(&artist);
    return out;
  });
  if (shown.empty()) return EmptyState(flow, Icon::Magnifier, "No matches", "No artist on your server has “" + filter + "” in their name.");
  rows_.Draw(flow, shown.size(), 2, S(64), [](size_t) { return S(64); }, [&](size_t i, const Box& box) {
    const ServerArtist& artist = *shown[i];
    const Id scope(artist.id);
    const Touch t = Press("open", box);
    const Group group;
    Portrait(ui, artist, {box.x, box.y + S(6), S(52), S(52)});
    const Style name = Sys(17, Weight::Semibold), under = Sys(14);
    const float x = box.x + S(66), room = box.Right() - S(24) - x;
    const float y = Snap(box.y + (box.h - type::LineHeight(name) - S(3) - type::LineHeight(under)) / 2);
    Text({x, y}, Ink(1), artist.name, name, room);
    Text({x, y + type::LineHeight(name) + S(3)}, Ink(ink::kSecondary), Summary(artist), under, room);
    Symbol(Icon::ChevronRight, {box.Right() - S(4.5f), box.Center().y}, 13, Ink(ink::kFaint), Weight::Semibold);
    group.Fade(Dim(t));
    if (t) ui.Go(Route::Artist(artist.id));
  });
}

std::string Summary(const ServerArtist& artist) {
  return Count((long long)(artist.albums.size() + artist.appearsOn.size()), "album") + " · " + Count(artist.songCount, "song");
}

namespace {

// Liked Songs and Recently Played. Only what is on the music server is listed; a note says how many songs that
// leaves out.
class CollectionPage : public Page {
public:
  explicit CollectionPage(bool recent) : recent_(recent) {}

  void Draw(Ui& ui, Flow& flow) override {
    AppModel& app = ui.app;
    const Ui::Mine& mine = ui.MineOnServer();
    const std::vector<Song>& all = recent_ ? app.library.Recent() : app.library.Liked();
    const std::vector<Song>& shown = recent_ ? mine.recent : mine.liked;
    static const std::vector<Album> none;
    const std::vector<Album>& albums = recent_ ? mine.recentAlbums : none;

    PageHeader(flow, recent_ ? "Recently Played" : "Liked Songs", shown.empty() ? "" : std::to_string(shown.size()) + (shown.size() == 1 ? " song" : " songs"), true);
    flow.Gap(20);
    if (all.empty() && (!recent_ || app.library.RecentAlbumSongs().empty())) {
      if (recent_) EmptyState(flow, Icon::Clock, "Nothing played yet", "Songs you listen to show up here.");
      else EmptyState(flow, Icon::Heart, "No liked songs yet", "Like any song to keep it here.");
      return;
    }
    Stack parts(flow, 20);
    if (!albums.empty()) {
      parts.Next();
      SectionHeader(flow, {.title = "Albums"});
      parts.Next();
      AlbumGrid(ui, flow, albumRows_, albums);
      if (!shown.empty()) {
        parts.Next();
        SectionHeader(flow, {.title = "Songs"});
      }
    }
    if (!shown.empty() || recent_) {
      parts.Next();
      Pills pills(flow);
      if (!shown.empty()) {
        if (pills.Add("Play", Icon::Play, true)) app.player.Play(shown, 0);
        if (pills.Add("Shuffle", Icon::Shuffle)) app.player.Play(shown, AnyOf(shown.size()), true);
      }
      if (recent_ && pills.Add("Clear", Icon::Trash)) ui.dialogs.Ask({"Clear recently played?", "Liked songs aren't affected.", "Clear", [&app] { app.library.ClearRecent(); }});
    }
    parts.Next();
    if (shown.empty() && albums.empty()) NothingOnServer(ui, flow, "None of these songs are on your server.");
    else if (!shown.empty()) {
      SongTable(ui, flow, songRows_, shown, {}, [&](int i) {
        const std::vector<Song> list = shown; // playing one changes what was played recently
        app.player.PlayOrToggle(list, i);
      });
      if (all.size() > shown.size()) {
        parts.Next();
        HiddenSongs(flow, all.size() - shown.size());
      }
    }
  }

private:
  const bool recent_;
  Rows albumRows_, songRows_;
};

// The listener's playlists, from the Playlists card on Home.
class PlaylistsPage : public Page {
public:
  void Draw(Ui& ui, Flow& flow) override {
    const PlaylistStore& playlists = ui.app.playlists;
    PageHeader(flow, "Playlists");
    flow.Gap(8);
    const Box heading = flow.Take(type::LineHeight(Sys(ly::kSectionTitle, Weight::Bold)));
    Text(heading.Min(), Ink(1), "Playlists", Sys(ly::kSectionTitle, Weight::Bold));
    SyncStatus(ui, heading.Right(), heading.Center().y, heading.w / 2);
    flow.Gap(6 + 8);

    const Box fresh = flow.Take(S(68));
    const Touch t = Press("new playlist", fresh, playlists.IsOpen());
    const Group group;
    const Box square{fresh.x, fresh.y + S(6), S(56), S(56)};
    DashedBorder(square, Ink(0.25f), S(radius::kArt), S(4));
    Symbol(Icon::Plus, square.Center(), 20, Ink(0.9f), Weight::Medium);
    TextIn({fresh.x + S(70), fresh.y, fresh.w - S(70), fresh.h}, Ink(0.95f), "New playlist", Sys(17, Weight::Semibold));
    group.Fade(Dim(t) * (playlists.IsOpen() ? 1 : 0.5f));
    if (t) ui.dialogs.NewPlaylist();

    flow.Gap(8);
    if (playlists.Playlists().empty()) {
      flow.Gap(12);
      Quiet(flow, playlists.IsLoaded() || playlists.GetSync() == PlaylistStore::Sync::Offline ? "Make a playlist here, or from any song's menu." : "Loading your playlists…");
      return flow.Gap(12);
    }
    Stack rows(flow, 2);
    for (const Playlist& playlist : playlists.Playlists()) {
      rows.Next();
      PlaylistRow(ui, flow, playlist, true);
    }
  }
};

class ServerAlbumsPage : public Page {
public:
  const char* SearchHint() const override { return "Albums and artists"; }
  void Draw(Ui& ui, Flow& flow) override {
    const size_t count = ui.app.serverIndex.Albums().size();
    PageHeader(flow, "Albums", count == 0 ? "" : Count((long long)count, "album"));
    flow.Gap(20);
    grid_.Draw(ui, flow, search);
  }

private:
  ServerAlbumsGrid grid_;
};

class ServerArtistsPage : public Page {
public:
  const char* SearchHint() const override { return "Artists"; }
  void Draw(Ui& ui, Flow& flow) override {
    const size_t count = ui.app.serverIndex.Artists().size();
    PageHeader(flow, "Artists", count == 0 ? "" : Count((long long)count, "artist"));
    flow.Gap(20);
    list_.Draw(ui, flow, search);
  }

private:
  ServerArtistsList list_;
};

} // namespace

std::unique_ptr<Page> MakeLikedPage() { return std::make_unique<CollectionPage>(false); }
std::unique_ptr<Page> MakeRecentPage() { return std::make_unique<CollectionPage>(true); }
std::unique_ptr<Page> MakePlaylistsPage() { return std::make_unique<PlaylistsPage>(); }
std::unique_ptr<Page> MakeServerAlbumsPage() { return std::make_unique<ServerAlbumsPage>(); }
std::unique_ptr<Page> MakeServerArtistsPage() { return std::make_unique<ServerArtistsPage>(); }

} // namespace som::ui
