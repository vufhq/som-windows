#include <algorithm>
#include "../format.h"
#include "../server_music.h"
#include "pages.h"

// An album's page and an artist's: from Apple's catalog, showing what of it is on the music server, or from the
// server itself.
namespace som::ui {
namespace {

using namespace look;
namespace ly = look::layout;

void AppleMusicLink(Ui& ui, ImVec2 at, const std::string& url) {
  if (TextLink("apple music", at, "Apple Music ↗", font::Detail(), Ink(ink::kMuted))) ui.Browse(url);
}

// What both kinds of album page start with.
struct AlbumHeader {
  int64_t id;
  const std::string &artwork, kind, title, artist;
  int64_t artistId;
  std::string details;
  bool explicit_ = false;
  std::string link;
};
void Header(Ui& ui, Flow& flow, const AlbumHeader& album, const std::vector<Song>& songs) {
  Player& player = ui.app.player;
  const bool current = player.ShowPlaying() && player.Current() && player.Current()->albumId == album.id;
  const Box cover = flow.Take(S(220));
  Artwork(album.artwork, album.id, Box::Around({Snap(cover.Center().x), cover.Center().y}, S(220), S(220)), S(radius::kCover));
  flow.Gap(16);
  TrackedCaption(flow, album.kind);
  flow.Gap(8);
  Paragraph(flow, Ink(1), album.title, font::Title());
  flow.Gap(8);
  const Style artist = font::Heading(0);
  if (album.artistId != 0) {
    if (TextLink("artist", {flow.x, flow.y}, album.artist, artist, Ink(0.8f), flow.w)) ui.Go(Route::Artist(album.artistId));
    flow.y += Measure(album.artist, artist, flow.w).y;
  } else Paragraph(flow, Ink(0.8f), album.artist, artist);
  if (!album.details.empty() || album.explicit_) {
    flow.Gap(8);
    const Box line = flow.Take(type::LineHeight(font::Detail()));
    const float width = album.details.empty() ? 0 : Text(line.Min(), Ink(ink::kSecondary), album.details, font::Detail()).x;
    if (album.explicit_) Explicit({line.x + (width > 0 ? width + S(8) : 0), Snap(line.y + (line.h - S(13)) / 2)}, 13);
  }
  if (!songs.empty()) {
    flow.Gap(16);
    Pills pills(flow);
    if (pills.Add(current ? "Pause" : "Play", current ? Icon::Pause : Icon::Play, true)) {
      if (current) player.Toggle();
      else player.Play(songs, 0);
    }
    if (pills.Add("Shuffle", Icon::Shuffle)) player.Play(songs, AnyOf(songs.size()), true);
  }
  if (!album.link.empty()) {
    flow.Gap(16);
    AppleMusicLink(ui, {flow.x, flow.y}, album.link);
    flow.y += type::LineHeight(font::Detail());
  }
}

class CatalogAlbumPage : public Page {
public:
  explicit CatalogAlbumPage(int64_t id) : id_(id) {}
  void Appear(Ui& ui) override { ui.app.catalog.LoadAlbumIfNeeded(id_); }

  void Draw(Ui& ui, Flow& flow) override {
    const AlbumPage& page = ui.app.catalog.AlbumFor(id_);
    flow.Gap(8);
    if (page.state == Load::Failed) {
      if (ErrorBlock(flow, "This album didn't load.")) ui.app.catalog.RetryAlbum(id_);
      return;
    }
    if (page.state != Load::Ready) return Skeleton(flow, 8);
    const std::vector<Song>& songs = songs_.Get({ui.app.serverIndex.Revision(), page.songs.size()}, [&] { return ui.app.serverIndex.OnServer(page.songs); });
    const Album& album = page.album;
    const format::Titled titled = format::AlbumTitle(album.title);
    std::string details = album.genre;
    if (!album.releaseDate.empty()) details += (details.empty() ? "" : " · ") + format::Year(album.releaseDate);
    Header(ui, flow, {album.id, album.artwork, titled.kind, titled.title, album.artist, album.artistId, details, album.explicit_, album.viewUrl}, songs);
    flow.Gap(24);
    if (songs.empty()) NothingOnServer(ui, flow, "None of this album's songs are on your server.");
    else {
      SongTable(ui, flow, rows_, songs, {false, true}, [&](int i) { ui.app.player.PlayOrToggle(songs, i); });
      if (page.songs.size() > songs.size()) {
        flow.Gap(24);
        HiddenSongs(flow, page.songs.size() - songs.size());
      }
    }
    flow.Gap(24 + 8);
    Stack lines(flow, 4);
    lines.Next();
    Paragraph(flow, Ink(ink::kSecondary), format::LongDate(album.releaseDate), font::Detail());
    if (!songs.empty()) {
      lines.Next();
      Paragraph(flow, Ink(ink::kSecondary), format::Summary(songs), font::Detail());
    }
    if (!album.copyright.empty()) {
      lines.Next();
      Paragraph(flow, Ink(ink::kFaint), album.copyright, font::Detail());
    }
  }

private:
  const int64_t id_;
  Rows rows_;
  Kept<std::vector<Song>, std::pair<int, size_t>> songs_;
};

class ServerAlbumPage : public Page {
public:
  explicit ServerAlbumPage(int64_t id) : id_(id) {}
  void Draw(Ui& ui, Flow& flow) override {
    const ServerIndex& server = ui.app.serverIndex;
    flow.Gap(8);
    const ServerAlbum* album = server.AlbumWith(id_);
    if (!album) {
      if (!server.Count()) return ServerListPending(ui, flow);
      return EmptyState(flow, Icon::Stack, "Not on your server any more", "This album may have been moved or removed from your server.");
    }
    std::string details = album->genre;
    if (album->year) details += (details.empty() ? "" : " · ") + std::to_string(*album->year);
    Header(ui, flow, {album->id, album->artwork, "Album", album->title, album->artist, album->artistId, details}, album->songs);
    flow.Gap(24);
    SongTable(ui, flow, rows_, album->songs, {false, true}, [&](int i) { ui.app.player.PlayOrToggle(album->songs, i); });
    flow.Gap(24 + 8);
    Paragraph(flow, Ink(ink::kSecondary), format::Summary(album->songs), font::Detail());
  }

private:
  const int64_t id_;
  Rows rows_;
};

class CatalogArtistPage : public Page {
public:
  explicit CatalogArtistPage(int64_t id) : id_(id) {}
  void Appear(Ui& ui) override { ui.app.catalog.LoadArtistIfNeeded(id_); }

  void Draw(Ui& ui, Flow& flow) override {
    AppModel& app = ui.app;
    const ArtistPage& page = app.catalog.ArtistFor(id_);
    flow.Gap(8);
    if (page.state == Load::Failed) {
      if (ErrorBlock(flow, "This artist didn't load.")) app.catalog.RetryArtist(id_);
      return;
    }
    if (page.state != Load::Ready) return Skeleton(flow, 6);
    const Shown& shown = shown_.Get({app.serverIndex.Revision(), page.songs.size() + page.albums.size()}, [&] {
      Shown out;
      out.songs = app.serverIndex.OnServer(page.songs);
      out.all = app.serverIndex.OnServer(page.albums);
      for (const Album& album : out.all) (format::AlbumTitle(album.title).kind == "Album" ? out.albums : out.singles).push_back(album);
      return out;
    });

    Stack header(flow, 14);
    if (!shown.all.empty()) {
      header.Next();
      Strip(flow, shown.all);
    }
    // iTunes has no artist photos, so the artist gets a quiet monogram.
    header.Next();
    const Box circle = flow.Take(S(124));
    Monogram(Box::Around({Snap(circle.Center().x), circle.Center().y}, S(124), S(124)), page.artist.name, Sys(44, Weight::Semibold), 0.8f);
    header.Next();
    TrackedCaption(flow, "Artist");
    header.Next();
    Paragraph(flow, Ink(1), page.artist.name, font::Title());
    if (!page.artist.genre.empty()) {
      header.Next();
      Paragraph(flow, Ink(ink::kSecondary), page.artist.genre, font::Detail());
    }
    if (!shown.songs.empty() || !page.viewUrl.empty()) {
      header.Next();
      const float line = type::LineHeight(font::Detail());
      const Box row = flow.Take(shown.songs.empty() ? line : S(ly::kHit));
      float x = row.x;
      if (!shown.songs.empty()) {
        if (Pill("play", {x, row.y}, "Play", Icon::Play, true)) app.player.Play(shown.songs, 0);
        x += PillWidth("Play", Icon::Play) + S(10);
      }
      if (!page.viewUrl.empty()) AppleMusicLink(ui, {x, Snap(row.y + (row.h - line) / 2)}, page.viewUrl);
    }

    if (shown.songs.empty() && shown.all.empty()) {
      flow.Gap(30);
      NothingOnServer(ui, flow, "None of this artist's music is on your server.");
    }
    if (!shown.songs.empty()) {
      flow.Gap(30);
      SectionHeader(flow, {.title = "Top songs"});
      SongTable(ui, flow, songRows_, shown.songs, {}, [&](int i) { app.player.PlayOrToggle(shown.songs, i); });
    }
    if (!shown.albums.empty()) {
      flow.Gap(30);
      SectionHeader(flow, {.title = "Albums"});
      AlbumGrid(ui, flow, albumRows_, shown.albums);
    }
    if (!shown.singles.empty()) {
      flow.Gap(30);
      const Id scope("singles");
      SectionHeader(flow, {.title = "Singles & EPs"});
      AlbumGrid(ui, flow, singleRows_, shown.singles);
    }
  }

private:
  struct Shown { std::vector<Song> songs; std::vector<Album> all, albums, singles; };

  // Up to four covers side by side, fading into the page.
  static void Strip(Flow& flow, const std::vector<Album>& albums) {
    const Box row = flow.Take(S(150));
    if (!Seen(row)) return;
    const int count = (int)std::min<size_t>(4, albums.size());
    const float side = row.w / (float)count, round = S(radius::kControl);
    for (int i = 0; i < count; ++i) {
      const float from = Snap(row.x + side * (float)i), to = Snap(row.x + side * (float)(i + 1));
      ImDrawFlags corners = ImDrawFlags_RoundNone;
      if (count == 1) corners = ImDrawFlags_RoundAll;
      else if (i == 0) corners = ImDrawFlags_RoundLeft;
      else if (i == count - 1) corners = ImDrawFlags_RoundRight;
      Artwork(albums[(size_t)i].artwork, albums[(size_t)i].id, {from, row.y, to - from, row.h}, round, corners);
    }
    GradientDown(row, Faded(kBg, 0), kBg, round);
  }

  const int64_t id_;
  Rows songRows_, albumRows_, singleRows_;
  Kept<Shown, std::pair<int, size_t>> shown_;
};

class ServerArtistPage : public Page {
public:
  explicit ServerArtistPage(int64_t id) : id_(id) {}
  void Draw(Ui& ui, Flow& flow) override {
    const ServerIndex& server = ui.app.serverIndex;
    flow.Gap(8);
    const ServerArtist* artist = server.ArtistWith(id_);
    if (!artist) {
      if (!server.Count()) return ServerListPending(ui, flow);
      return EmptyState(flow, Icon::Person, "Not on your server any more", "This artist's music may have been moved or removed from your server.");
    }
    const Shown& shown = shown_.Get(server.Revision(), [&] {
      const ServerIndex::ArtistAlbums albums = server.AlbumsOf(*artist);
      return Shown{AsAlbums(albums.own), AsAlbums(albums.appearsOn), server.SongsOf(*artist)};
    });
    const Box circle = flow.Take(S(124));
    Portrait(ui, *artist, Box::Around({Snap(circle.Center().x), circle.Center().y}, S(124), S(124)));
    flow.Gap(14);
    TrackedCaption(flow, "Artist");
    flow.Gap(14);
    Paragraph(flow, Ink(1), artist->name, font::Title());
    flow.Gap(14);
    Paragraph(flow, Ink(ink::kSecondary), Summary(*artist), font::Detail());
    if (!shown.songs.empty()) {
      flow.Gap(14);
      PlayAndShuffle(ui, flow, shown.songs);
    }
    if (!shown.own.empty()) {
      flow.Gap(30);
      SectionHeader(flow, {.title = "Albums"});
      AlbumGrid(ui, flow, ownRows_, shown.own);
    }
    if (!shown.appearsOn.empty()) {
      flow.Gap(30);
      const Id scope("appears on");
      SectionHeader(flow, {.title = "Appears on"});
      AlbumGrid(ui, flow, otherRows_, shown.appearsOn);
    }
  }

private:
  struct Shown { std::vector<Album> own, appearsOn; std::vector<Song> songs; };
  const int64_t id_;
  Rows ownRows_, otherRows_;
  Kept<Shown, int> shown_;
};

} // namespace

// Albums and artists from the music server have IDs of their own.
std::unique_ptr<Page> MakeAlbumPage(int64_t id) {
  if (server_id::IsServer(id)) return std::make_unique<ServerAlbumPage>(id);
  return std::make_unique<CatalogAlbumPage>(id);
}
std::unique_ptr<Page> MakeArtistPage(int64_t id) {
  if (server_id::IsServer(id)) return std::make_unique<ServerArtistPage>(id);
  return std::make_unique<CatalogArtistPage>(id);
}

std::unique_ptr<Page> MakePage(const Shell::Section& section) {
  using Kind = Shell::Section::Kind;
  switch (section.kind) {
  case Kind::Home: return MakeHomePage();
  case Kind::Explore: return MakeExplorePage();
  case Kind::Search: return MakeSearchPage();
  case Kind::Liked: return MakeLikedPage();
  case Kind::Recent: return MakeRecentPage();
  case Kind::Albums: return MakeServerAlbumsPage();
  case Kind::Artists: return MakeServerArtistsPage();
  case Kind::Playlist: return MakePlaylistPage(section.playlist);
  }
  return MakeHomePage();
}
std::unique_ptr<Page> MakePage(const Route& route) {
  using Kind = Route::Kind;
  switch (route.kind) {
  case Kind::Album: return MakeAlbumPage(route.id);
  case Kind::Artist: return MakeArtistPage(route.id);
  case Kind::Playlist: return MakePlaylistPage(route.playlist);
  case Kind::ServerGenre: return MakeGenrePage(route.genre);
  case Kind::Decade: return MakeDecadePage((int)route.id);
  case Kind::Liked: return MakeLikedPage();
  case Kind::Recent: return MakeRecentPage();
  case Kind::Playlists: return MakePlaylistsPage();
  case Kind::ServerAlbums: return MakeServerAlbumsPage();
  case Kind::ServerArtists: return MakeServerArtistsPage();
  }
  return MakeHomePage();
}

} // namespace som::ui
