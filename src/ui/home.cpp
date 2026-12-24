#include <algorithm>
#include "../dates.h"
#include "../format.h"
#include "pages.h"

// Home: the som™ header with search and the account, filter chips, then Continue listening (once there is
// something to continue), For you, Your library, Your playlists, and albums to go on to.
namespace som::ui {
namespace {

using namespace look;
namespace ly = look::layout;
constexpr float kTopRow = 41; // the logotype's line

// The store's top songs that are on the music server, ten at a time, and its top albums.
class Charts {
public:
  void Songs(Ui& ui, Flow& flow) {
    const som::Charts& top = ui.app.catalog.Top();
    const std::vector<Song>& songs = songs_.Get({ui.app.serverIndex.Revision(), top.songs.size()}, [&] { return ui.app.serverIndex.OnServer(top.songs); });
    Heading heading{"Top Songs", "Most played in " + ui.app.catalog.CountryName() + " on Apple Music"};
    if (top.songsState == Load::Ready && songs.size() > 10) heading.link = expanded_ ? "Show less" : "Show all";
    if (SectionHeader(flow, heading)) expanded_ = !expanded_;
    if (top.songsState == Load::Failed) {
      if (ErrorBlock(flow, "The charts didn't load.")) ui.app.catalog.RetryTop();
    } else if (top.songsState != Load::Ready) Skeleton(flow, 6);
    else if (songs.empty()) NothingOnServer(ui, flow, "None of the top songs are on your server.", true);
    else SongTable(ui, flow, rows_, songs, {true, false, expanded_ ? 25u : 10u}, [&](int i) { ui.app.player.PlayOrToggle(songs, i); });
  }
  void Albums(Ui& ui, Flow& flow) {
    const som::Charts& top = ui.app.catalog.Top();
    const std::vector<Album>& albums = albums_.Get({ui.app.serverIndex.Revision(), top.albums.size()}, [&] { return ui.app.serverIndex.OnServer(top.albums); });
    SectionHeader(flow, {"Top Albums", "Most played in " + ui.app.catalog.CountryName() + " on Apple Music"});
    if (top.albumsState == Load::Failed) {
      if (ErrorBlock(flow, "The album chart didn't load.")) ui.app.catalog.RetryTop();
    } else if (top.albumsState != Load::Ready) Skeleton(flow, 3);
    else if (albums.empty()) NothingOnServer(ui, flow, "None of the top albums are on your server.", true);
    else AlbumShelf(ui, flow, shelf_, albums);
  }

private:
  bool expanded_ = false;
  Rows rows_;
  Scrolled shelf_;
  Kept<std::vector<Song>, std::pair<int, size_t>> songs_;
  Kept<std::vector<Album>, std::pair<int, size_t>> albums_;
};

class HomePage : public Page {
public:
  void Appear(Ui& ui) override {
    ui.app.catalog.LoadTopIfNeeded();
    ui.app.forYou.RefreshIfNeeded();
  }

  void Behind(Ui& ui, const Box& all) override { SmokeBehind(ui, all); }

  void Draw(Ui& ui, Flow& flow) override {
    AppModel& app = ui.app;
    // The chart is what picks come from at first, so they fill in once it arrives. So do new songs on the
    // music server, and a server set up or taken away.
    const Basis basis{app.catalog.Top().songs.size(), app.serverIndex.Revision(), app.serverIndex.GetState() == ServerIndex::State::NotSetUp};
    if (basis_ && !(*basis_ == basis)) app.forYou.RefreshIfNeeded();
    basis_ = basis;

    flow.Gap(6);
    const Box top = flow.Take(S(kTopRow));
    Logotype({top.x, top.y}, ly::kLogotype);
    const float middle = top.Center().y;
    AccountButton(ui, {top.Right() - S(30), Snap(middle - S(15))});
    const Box search = Box::Around({top.Right() - S(30 + 4 + 16), middle}, S(ly::kHit), S(ly::kHit));
    const Touch t = Press("search", search);
    Symbol(Icon::Magnifier, search.Center(), 21, Ink(0.95f * Dim(t)));
    if (t) ui.shell.Show(Shell::Section::Kind::Search);

    flow.Gap(spacing::kSection);
    const Box chips = flow.Take(S(ly::kChipHeight));
    collapsed_ = chips.y < view.y + 1;
    Pick(ChipBar("filters", chips.Inset(-S(ly::kPagePadding), 0), Titles(), chip_, chips_, {.inset = ly::kPagePadding}));

    const auto next = [&] { flow.Gap(spacing::kSection); };
    switch (chip_) {
    case 0: Home(ui, flow); break;
    case 1:
      next();
      charts_.Songs(ui, flow);
      next();
      charts_.Albums(ui, flow);
      break;
    case 2: next(); GenreGrid(ui, flow); break;
    case 3:
      next();
      Everything(ui, flow, "Albums", app.serverIndex.Albums().size(), "album", {Route::Kind::ServerAlbums});
      albums_.Draw(ui, flow);
      break;
    case 4:
      next();
      YourArtists(ui, flow);
      next();
      Everything(ui, flow, "All artists", app.serverIndex.Artists().size(), "artist", {Route::Kind::ServerArtists});
      artists_.Draw(ui, flow);
      break;
    case 5: next(); Library(ui, flow); break;
    }
  }

  // Once the chips have scrolled to the top, a slim bar with the logo, the chips and the account stays there.
  float BarHeight(Ui&) override { return kSlim * slim_.To(collapsed_ ? 1.0f : 0.0f, Curve::Snappy, 0.25f); }
  void Bar(Ui& ui, const Box& box) override {
    const Box row{box.x + S(ly::kPagePadding), box.Bottom() - S(kSlim - 4), box.w - S(ly::kPagePadding * 2 - 4), S(ly::kHit)};
    const float width = Logotype({row.x, Snap(row.Center().y - S(ly::kCompactLogotype * 1.193f / 2))}, ly::kCompactLogotype);
    if (Press("som", {row.x, row.y, width, row.h})) scroll.Ease(0, Curve::Snappy, 0.35f);
    AccountButton(ui, {row.Right() - S(30), row.y + S(1)});
    const float left = row.x + width + S(10);
    Pick(ChipBar("slim", {left, row.y, row.Right() - S(40) - left, row.h}, Titles(), chip_, slimChips_, {.compact = true, .show = !wasSlim_}));
    wasSlim_ = true;
  }

private:
  static constexpr float kSlim = ly::kHit + 8;
  struct Basis { size_t chart; int server; bool notSetUp; bool operator==(const Basis&) const = default; };

  static const std::vector<const char*>& Titles() {
    static const std::vector<const char*> titles{"Home", "Discover", "Genres", "Albums", "Artists", "Library"};
    return titles;
  }
  // A chip picked from the slim bar shows its page from the top.
  void Pick(int chip) {
    if (!collapsed_) wasSlim_ = false;
    if (chip == chip_) return;
    chip_ = chip;
    if (collapsed_) scroll.Ease(0, Curve::Snappy, 0.35f);
    Animate();
  }

  void Home(Ui& ui, Flow& flow) {
    AppModel& app = ui.app;
    const Ui::Mine& mine = ui.MineOnServer();
    if (!mine.recentAlbums.empty()) {
      flow.Gap(spacing::kSection);
      SectionHeader(flow, {.title = "Continue listening", .size = ly::kHomeSection});
      AlbumShelf(ui, flow, Shelf("recent"), {mine.recentAlbums.begin(), mine.recentAlbums.begin() + (ptrdiff_t)std::min<size_t>(12, mine.recentAlbums.size())});
    }
    flow.Gap(spacing::kSection);
    ForYou(ui, flow);
    flow.Gap(spacing::kSection);
    if (SectionHeader(flow, {.title = "Your library", .chevron = true, .size = ly::kHomeSection})) ui.Go({Route::Kind::Playlists});
    LibraryCards(ui, flow);
    if (!app.playlists.Playlists().empty()) {
      flow.Gap(spacing::kSection);
      SectionHeader(flow, {.title = "Your playlists", .size = ly::kHomeSection});
      PlaylistShelf(ui, flow, Shelf("playlists"));
    }
    Discovery(ui, flow);
  }

  void ForYou(Ui& ui, Flow& flow) {
    AppModel& app = ui.app;
    const std::vector<Playlist>& playlists = app.playlists.Playlists();
    const bool hasTaste = !app.library.Liked().empty() || !app.library.Recent().empty() || std::ranges::any_of(playlists, [](const Playlist& p) { return !p.entries.empty(); });
    // Built from songs on the music server; filtered again in case the server's list has changed since.
    const std::vector<Song> songs = app.serverIndex.OnServer(app.forYou.Songs());
    const float pill = songs.empty() ? 0 : OutlinePillWidth("Play all");
    // The heading and the pill are each centred in the taller one's height.
    const Heading heading{.title = "For you", .subtitle = hasTaste ? "" : "Popular right now. Like songs and make playlists, and this learns what you like.", .size = ly::kHomeSection};
    const float room = flow.w - (pill > 0 ? pill + S(12) : 0);
    float tall = type::LineHeight(Sys(ly::kHomeSection, Weight::Bold)) + S(spacing::kHeading);
    if (!heading.subtitle.empty()) tall += S(4) + Measure(heading.subtitle, font::Detail(0), room).y;
    const float row = std::max(tall, pill > 0 ? S(36 + spacing::kHeading) : 0);
    Flow words{flow.x, Snap(flow.y + (row - tall) / 2), room};
    SectionHeader(words, heading);
    if (pill > 0 && OutlinePill("play all", {flow.x + flow.w - pill, Snap(flow.y + (row - S(36 + spacing::kHeading)) / 2)}, "Play all")) app.player.Play(songs, 0);
    flow.y += row;

    if (!songs.empty()) QuickPicks(ui, flow, Shelf("for you"), songs, [&](int i) { app.player.PlayOrToggle(songs, i); });
    else if (app.forYou.GetState() == Load::Failed) {
      if (ErrorBlock(flow, "Recommendations didn't load.")) app.forYou.RefreshIfNeeded(true);
    } else if (app.forYou.GetState() == Load::Ready || app.serverIndex.GetState() == ServerIndex::State::NotSetUp)
      NothingOnServer(ui, flow, "Nothing to recommend from your server yet. As you add music to it, picks show up here.", true);
    else Skeleton(flow, ly::kQuickPickRows);
  }

  // Albums on the server to play next: more by the artists the listener plays most, then some they haven't
  // played lately, which change each day. Neither shows until the server's list has loaded.
  void Discovery(Ui& ui, Flow& flow) {
    AppModel& app = ui.app;
    const ServerIndex& server = app.serverIndex;
    const Discovered& found = discovered_.Get({app.library.Revision(), app.playlists.Revision(), server.Revision(), app.blocklist.ArtistIds().size(), ServerIndex::DaySeed(dates::Now())}, [&] {
      std::vector<Song> played = app.library.RecentAlbumSongs();
      played.insert(played.end(), app.library.Recent().begin(), app.library.Recent().end());
      // By the name the server knows them by, and never anyone they've said they're not interested in.
      std::vector<std::string> names;
      for (const ArtistRef& artist : app.TopArtists(8)) {
        if (app.blocklist.ArtistIds().contains(artist.id)) continue;
        const ServerArtist* known = server.ArtistWith(artist.id);
        names.push_back(known ? known->name : artist.name);
      }
      const ServerIndex::AlbumList yours = server.AlbumsByArtistsNamed(names, played, 12);
      std::set<int64_t> shown;
      for (const ServerAlbum* album : yours) shown.insert(album->id);
      return Discovered{AsAlbums(yours), AsAlbums(server.AlbumsToTry(played, shown, ServerIndex::DaySeed(dates::Now()), 12))};
    });
    if (!found.yours.empty()) {
      flow.Gap(spacing::kSection);
      SectionHeader(flow, {.title = "More from your artists", .subtitle = "Albums by artists you play that you haven't played lately", .size = ly::kHomeSection});
      AlbumShelf(ui, flow, Shelf("yours"), found.yours);
    }
    if (!found.toTry.empty()) {
      flow.Gap(spacing::kSection);
      SectionHeader(flow, {.title = "Try something new", .subtitle = "Albums on your server you haven't played lately, new each day", .size = ly::kHomeSection});
      AlbumShelf(ui, flow, Shelf("new"), found.toTry);
    }
  }

  // Everything of one kind on the server, with a link to the same list on a page of its own, where it can be
  // searched.
  static void Everything(Ui& ui, Flow& flow, const char* title, size_t count, const char* noun, Route route) {
    Heading heading{.title = title};
    if (count > 0) {
      heading.subtitle = Count((long long)count, noun) + " on your server";
      heading.link = "Search";
    }
    if (SectionHeader(flow, heading)) ui.Go(std::move(route));
  }

  // The artists the listener plays, likes and keeps in playlists most.
  void YourArtists(Ui& ui, Flow& flow) {
    const AppModel& app = ui.app;
    const std::vector<ArtistRef>& artists = top_.Get({app.library.Revision(), app.playlists.Revision()}, [&] { return app.TopArtists(24); });
    SectionHeader(flow, {"Your artists", artists.empty() ? "" : "From what you like, play and keep in playlists"});
    if (artists.empty()) return Quiet(flow, "Play and like a few songs, and the artists you listen to most show up here.");
    const Columns columns = Columns::Fit(flow.w, 150, 0, 10);
    const float height = S(ly::kHit);
    for (size_t i = 0; i < artists.size(); ++i) {
      const float x = flow.x + columns.At((int)(i % (size_t)columns.count)), y = flow.y + (float)(i / (size_t)columns.count) * (height + S(10));
      ArtistChip(ui, {x, y, std::min(columns.width, ArtistChipWidth(artists[i])), height}, artists[i]);
    }
    const float rows = (float)columns.RowsOf(artists.size());
    flow.y += rows * height + (rows - 1) * S(10);
  }

  static void Library(Ui& ui, Flow& flow) {
    LibraryCards(ui, flow);
    flow.Gap(spacing::kSection);
    const PlaylistStore& playlists = ui.app.playlists;
    const Box row = flow.Take(S(ly::kHit));
    const Style title = Sys(ly::kSectionTitle, Weight::Bold);
    TextIn(row, Ink(1), "Playlists", title);
    const Box plus{row.Right() - S(ly::kHit), row.y, S(ly::kHit), S(ly::kHit)};
    const Touch t = Press("new playlist", plus, playlists.IsOpen());
    Symbol(Icon::Plus, plus.Center(), 17, Ink(0.95f * Dim(t) * (playlists.IsOpen() ? 1 : 0.4f)), Weight::Semibold);
    if (t) ui.dialogs.NewPlaylist();
    SyncStatus(ui, plus.x - S(8), row.Center().y, row.w / 2);
    flow.Gap(4);
    if (playlists.Playlists().empty()) return Quiet(flow, "Make a playlist with +, or from any song's menu.");
    Stack rows(flow, 4);
    for (const Playlist& playlist : playlists.Playlists()) {
      rows.Next();
      PlaylistRow(ui, flow, playlist, false);
    }
  }

  int chip_ = 0;
  bool collapsed_ = false, wasSlim_ = false;
  Eased slim_{0};
  Scrolled chips_, slimChips_;
  std::optional<Basis> basis_;
  Charts charts_;
  ServerAlbumsGrid albums_;
  ServerArtistsList artists_;
  struct Discovered { std::vector<Album> yours, toTry; };
  struct DiscoveryBasis { int library = 0, playlists = 0, server = 0; size_t hidden = 0; uint64_t day = 0; bool operator==(const DiscoveryBasis&) const = default; };
  Kept<Discovered, DiscoveryBasis> discovered_;
  Kept<std::vector<ArtistRef>, std::pair<int, int>> top_;
};

} // namespace

std::unique_ptr<Page> MakeHomePage() { return std::make_unique<HomePage>(); }

} // namespace som::ui
