#include <algorithm>
#include "pages.h"

// Explore: the listener's music server to browse. Its genres, its decades, the artists with the most on it, then
// shelves from its biggest genres. Everything comes from the server's list som keeps, so it opens at once and
// works without a connection.
namespace som::ui {
namespace {

using namespace look;
namespace ly = look::layout;

class ExplorePage : public Page {
public:
  void Draw(Ui& ui, Flow& flow) override {
    const ServerIndex& server = ui.app.serverIndex;
    PageHeader(flow, "Explore", Subtitle(server));
    flow.Gap(spacing::kSection);
    if (server.Albums().empty()) return ServerListPending(ui, flow);

    constexpr size_t kGenreLimit = 10; // before "Show all"
    Heading genres{.title = "Genres"};
    if (server.Genres().size() > kGenreLimit) genres.link = allGenres_ ? "Show less" : "Show all";
    if (SectionHeader(flow, genres)) allGenres_ = !allGenres_;
    GenreGrid(ui, flow, allGenres_ ? SIZE_MAX : kGenreLimit);
    if (!server.Decades().empty()) Decades(ui, flow);
    Artists(ui, flow);

    const std::vector<Big>& big = big_.Get(server.Revision(), [&] {
      std::vector<Big> out;
      for (const ServerGenre& genre : server.Genres()) {
        if (out.size() == 3) break;
        const std::vector<int64_t> first(genre.albums.begin(), genre.albums.begin() + (ptrdiff_t)std::min<size_t>(16, genre.albums.size()));
        out.push_back({genre.id, genre.name, genre.albums.size(), AsAlbums(server.AlbumsWith(first))});
      }
      return out;
    });
    for (const Big& genre : big) {
      flow.Gap(spacing::kSection);
      const Id scope(genre.id.c_str());
      if (SectionHeader(flow, {.title = genre.name, .subtitle = Count((long long)genre.count, "album"), .chevron = true})) ui.Go(Route::Genre(genre.id));
      AlbumShelf(ui, flow, Shelf(genre.id), genre.albums);
    }
  }

private:
  struct Big { std::string id, name; size_t count; std::vector<Album> albums; };

  static std::string Subtitle(const ServerIndex& server) {
    if (server.Albums().empty()) return "Your music server, by genre, decade and artist";
    std::string out = Count((long long)server.Albums().size(), "album") + " · " + Count((long long)server.Artists().size(), "artist");
    if (!server.Genres().empty()) out += " · " + Count((long long)server.Genres().size(), "genre");
    return out + " on your server";
  }

  static void Decades(Ui& ui, Flow& flow) {
    flow.Gap(spacing::kSection);
    SectionHeader(flow, {.title = "Decades"});
    const std::vector<ServerDecade>& decades = ui.app.serverIndex.Decades();
    const Columns columns = Columns::Fit(flow.w, 120, 0, spacing::kTile);
    const Style name = Sys(20, Weight::Bold), under = font::Detail();
    const float height = Snap(S(28 + 2) + type::LineHeight(name) + type::LineHeight(under));
    for (size_t i = 0; i < decades.size(); ++i) {
      const Box box{flow.x + columns.At((int)(i % (size_t)columns.count)), flow.y + (float)(i / (size_t)columns.count) * (height + columns.gap), columns.width, height};
      if (!Seen(box)) continue;
      const Id scope((int64_t)decades[i].id);
      const Touch t = Press("open", box);
      const Group group;
      Fill(box, kCard, S(radius::kCard));
      Text({box.x + S(14), box.y + S(14)}, Ink(1), decades[i].Name(), name);
      Text({box.x + S(14), box.y + S(16) + type::LineHeight(name)}, Ink(ink::kSecondary), Count((long long)decades[i].albums.size(), "album"), under, box.w - S(28));
      Border(box, Ink(0.08f), S(radius::kCard));
      group.Fade(Dim(t));
      if (t) ui.Go(Route::Decade(decades[i].id));
    }
    const float rows = (float)columns.RowsOf(decades.size());
    flow.y += rows * height + (rows - 1) * columns.gap;
  }

  // The artists with the most albums on the server, in a row of portraits.
  void Artists(Ui& ui, Flow& flow) {
    const ServerIndex& server = ui.app.serverIndex;
    const std::vector<const ServerArtist*>& artists = artists_.Get(server.Revision(), [&] {
      std::vector<const ServerArtist*> all;
      for (const ServerArtist& artist : server.Artists()) all.push_back(&artist);
      std::ranges::stable_sort(all, [](const ServerArtist* a, const ServerArtist* b) { return a->albums.size() != b->albums.size() ? a->albums.size() > b->albums.size() : a->songCount > b->songCount; });
      all.resize(std::min<size_t>(16, all.size()));
      return all;
    });
    if (artists.empty()) return;
    flow.Gap(spacing::kSection);
    if (SectionHeader(flow, {.title = "Artists", .subtitle = "The most music on your server", .chevron = true})) ui.Go({Route::Kind::ServerArtists});
    const Style name = Aligned(font::Medium(), Align::Center), under = Aligned(font::Detail(), Align::Center);
    const float side = S(120), height = side + S(16) + type::LineHeight(name) + type::LineHeight(under);
    ui::Shelf(flow, Shelf("artists"), "artists", artists.size(), side, Snap(height), [&](size_t i, const Box& box) {
      const ServerArtist& artist = *artists[i];
      const Touch t = Press("open", box);
      const Group group;
      Portrait(ui, artist, {box.x, box.y, side, side});
      const float y = box.y + side + S(8);
      Text({box.x, y}, Ink(0.95f), artist.name, name, side);
      Text({box.x, y + type::LineHeight(name) + S(8)}, Ink(ink::kSecondary), Count((long long)artist.albums.size(), "album"), under, side);
      group.Fade(Dim(t));
      if (t) ui.Go(Route::Artist(artist.id));
    });
  }

  bool allGenres_ = false;
  Kept<std::vector<Big>, int> big_;
  Kept<std::vector<const ServerArtist*>, int> artists_;
};

// Some of the server's albums: a title, how many, Play and Shuffle for every song on them, and the albums as a
// grid, newest first. For one genre, or one decade.
class AlbumsPage : public Page {
public:
  AlbumsPage(std::string genre, int decade) : genre_(std::move(genre)), decade_(decade) {}

  void Behind(Ui&, const Box& all) override {
    if (tint_) GradientDown({all.x, all.y, all.w, S(320)}, Faded(*tint_, 0.35f), Faded(*tint_, 0));
  }

  void Draw(Ui& ui, Flow& flow) override {
    const ServerIndex& server = ui.app.serverIndex;
    const Found& found = found_.Get(server.Revision(), [&] {
      Found out;
      const std::vector<int64_t>* ids = nullptr;
      if (decade_) {
        const ServerDecade* decade = server.DecadeOf(decade_);
        out.title = decade ? decade->Name() : std::to_string(decade_) + "s";
        if (decade) ids = &decade->albums;
      } else {
        const ServerGenre* genre = server.GenreWith(genre_);
        out.title = genre ? genre->name : "Genre";
        if (genre) ids = &genre->albums;
        if (genre) out.tint = SeersuckerPalette::ForGenre(genre->name).Lead();
      }
      if (!ids) return out;
      const ServerIndex::AlbumList albums = server.AlbumsWith(*ids);
      for (const ServerAlbum* album : albums) out.songs.insert(out.songs.end(), album->songs.begin(), album->songs.end());
      out.albums = AsAlbums(albums);
      return out;
    });
    tint_ = found.tint;
    PageHeader(flow, found.title, found.albums.empty() ? "" : Count((long long)found.albums.size(), "album") + " · " + Count((long long)found.songs.size(), "song"));
    flow.Gap(20);
    if (server.Albums().empty()) return ServerListPending(ui, flow);
    if (found.albums.empty()) return EmptyState(flow, Icon::Stack, "Not on your server any more", "Nothing on your server is tagged this way now.");
    PlayAndShuffle(ui, flow, found.songs);
    flow.Gap(20);
    AlbumGrid(ui, flow, rows_, found.albums);
  }

private:
  struct Found { std::string title; std::vector<Album> albums; std::vector<Song> songs; std::optional<ImU32> tint; };
  const std::string genre_;
  const int decade_; // 0 for a genre
  std::optional<ImU32> tint_;
  Kept<Found, int> found_;
  Rows rows_;
};

} // namespace

std::unique_ptr<Page> MakeExplorePage() { return std::make_unique<ExplorePage>(); }
std::unique_ptr<Page> MakeGenrePage(const std::string& id) { return std::make_unique<AlbumsPage>(id, 0); }
std::unique_ptr<Page> MakeDecadePage(int year) { return std::make_unique<AlbumsPage>("", year); }

} // namespace som::ui
