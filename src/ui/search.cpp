#include <algorithm>
#include "../text.h"
#include "pages.h"

// Search: songs, albums and artists from Apple's catalog. What isn't on the listener's server is greyed out.
namespace som::ui {
namespace {

using namespace look;

class SearchPage : public Page {
public:
  const char* SearchHint() const override { return "Search music"; }
  void Appear(Ui&) override { Typed(); }
  void Submitted(Ui& ui) override { ui.app.catalog.PerformSearch(search); }

  void Draw(Ui& ui, Flow& flow) override {
    // As you type: each pause, not each keystroke, makes one request.
    if (search != query_) Typed();
    if (due_ >= 0) {
      if (Now() >= due_) {
        due_ = -1;
        ui.app.catalog.PerformSearch(search);
      } else WakeIn(due_ - Now());
    }
    const std::string trimmed = text::Trim(search);
    const bool enough = text::Length(trimmed) >= 2;
    PageHeader(flow, "Search", enough ? "Results for “" + trimmed + "”" : "", true);
    flow.Gap(30);
    const SearchPageResults& results = ui.app.catalog.Search();
    if (!enough) EmptyState(flow, Icon::Magnifier, "Find any song", "Search songs, albums and artists from the Apple Music catalog.");
    else if (results.query != trimmed || results.state == Load::Loading || results.state == Load::Idle) Skeleton(flow, 6);
    else if (results.state == Load::Failed) {
      if (ErrorBlock(flow, "Search didn't go through.")) ui.app.catalog.RetrySearch();
    } else if (results.songs.empty() && results.albums.empty() && results.artists.empty())
      EmptyState(flow, Icon::Magnifier, "No results", "Try another spelling, or search for the artist.");
    else Results(ui, flow, results);
  }

private:
  using SearchPageResults = som::SearchPage;

  void Typed() {
    query_ = search;
    expanded_ = false;
    due_ = Now() + 0.35;
    Animate();
  }

  void Results(Ui& ui, Flow& flow, const SearchPageResults& results) {
    Stack sections(flow, 30);
    if (!results.songs.empty()) {
      const auto play = [&](int i) { ui.app.player.PlayOrToggle(results.songs, i); };
      sections.Next();
      TopResult(ui, flow, results.songs[0], play);
      sections.Next();
      Heading heading{.title = "Songs"};
      if (results.songs.size() > 6) heading.link = expanded_ ? "Show less" : "Show all";
      if (SectionHeader(flow, heading)) expanded_ = !expanded_;
      SongTable(ui, flow, songs_, results.songs, {true, false, expanded_ ? 25u : 6u}, play);
    }
    if (!results.artists.empty()) {
      sections.Next();
      SectionHeader(flow, {.title = "Artists"});
      // Two in a row.
      Stack rows(flow, 10);
      for (size_t i = 0; i < results.artists.size(); i += 2) {
        rows.Next();
        const Box row = flow.Take(S(layout::kHit));
        float x = row.x;
        for (size_t j = i; j < std::min(i + 2, results.artists.size()); ++j) {
          const float width = std::min(ArtistChipWidth(results.artists[j]), (row.w - S(10)) / 2);
          ArtistChip(ui, {x, row.y, width, row.h}, results.artists[j]);
          x += width + S(10);
        }
      }
    }
    if (!results.albums.empty()) {
      sections.Next();
      SectionHeader(flow, {.title = "Albums"});
      AlbumGrid(ui, flow, albums_, results.albums, true);
    }
  }

  static void TopResult(Ui& ui, Flow& flow, const Song& song, const std::function<void(int)>& play) {
    const Player& player = ui.app.player;
    const bool playable = player.IsPlayable(song), current = player.ShowPlaying() && player.Current() && player.Current()->id == song.id;
    const float pad = S(18), left = flow.x + pad + S(88 + 16), room = flow.w - pad * 2 - S(88 + 16);
    const Style caption = Sys(11, Weight::Medium), title = font::Heading(2), artist = font::Body(), note = font::Detail();
    float words = type::LineHeight(caption) + S(6) + Measure(song.title, title, room).y;
    if (song.artistId != 0) words += S(6) + type::LineHeight(artist);
    if (!playable) words += S(6) + type::LineHeight(note);
    const float top = std::max(S(88), words);
    const Box box = flow.Take(Snap(pad * 2 + top + S(14 + layout::kHit)));
    if (!Seen(box)) return;
    const Id scope("top result");
    Fill(box, kSurface, S(radius::kCard));
    Border(box, Ink(ink::kBorder), S(radius::kCard));
    if (RightClicked(box)) ui.menus.Open(SongMenu(ui, song));
    {
      const Missing missing(!playable);
      Artwork(song.artwork, song.albumId, {box.x + pad, box.y + pad, S(88), S(88)}, S(radius::kThumb));
    }
    Flow lines{left, box.y + pad, room};
    TrackedCaption(lines, "Top result");
    lines.Gap(6);
    lines.y += Text({lines.x, lines.y}, Ink(1), song.title, title, room).y;
    if (song.artistId != 0) {
      lines.Gap(6);
      if (TextLink("artist", {lines.x, lines.y}, song.artist, artist, Ink(0.66f), room)) ui.Go(Route::Artist(song.artistId));
      lines.y += type::LineHeight(artist);
    }
    if (!playable) {
      lines.Gap(6);
      Text({lines.x, lines.y}, Ink(ink::kMuted), kNotOnServer, note, room);
    }
    const Missing missing(!playable);
    if (Pill("play", {box.x + pad, box.Bottom() - pad - S(layout::kHit)}, current ? "Pause" : "Play", current ? Icon::Pause : Icon::Play, true)) play(0);
  }

  std::string query_;
  bool expanded_ = false;
  double due_ = -1;
  Rows songs_, albums_;
};

} // namespace

std::unique_ptr<Page> MakeSearchPage() { return std::make_unique<SearchPage>(); }

} // namespace som::ui
