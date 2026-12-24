#pragma once
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "ui.h"

// What several screens share, after the Mac's Views/Components. Sizes are in points; places and boxes, in
// pixels.
namespace som::ui {

// --- Pictures ---------------------------------------------------------------------------------------

// som's own cover, silver orbits on black, for where there is no artwork or none yet. `box` may be wider than
// it is high; the orbits fill it.
void Orbital(const Box& box, int index, float rounding = 0, ImDrawFlags corners = 0);
// Backdrop::Draw's small copy of one.
std::vector<uint8_t> LittleOrbital(int index);
// A cover. `rounding` is in pixels.
void Artwork(const std::string& artwork, int64_t seed, const Box& box, float rounding, ImDrawFlags corners = 0);
void PlaylistArt(Ui& ui, const Playlist& playlist, const Box& box, float rounding);
// The first letter of a name in a circle.
void Monogram(const Box& box, const std::string& name, const Style& style, float ink);
void Portrait(Ui& ui, const ServerArtist& artist, const Box& box);
void Avatar(const AuthUser* user, const Box& box);
void Explicit(ImVec2 at, float size);
struct Bars { int count = 4; float width = 2, gap = 2, height = 14; };
float WidthOf(const Bars& bars);
void Waveform(ImVec2 left, const Bars& bars, bool playing, ImU32 color); // `left` is the middle of its left edge
float Logotype(ImVec2 at, float size, float opacity = 1);                // returns its width
// Words over a picture, with a soft shadow of their own.
ImVec2 ShadedText(ImVec2 at, ImU32 color, std::string_view text, const Style& style, float width, float radius = 4, float offsetY = 1);
// How wide a symbol is beside text, in pixels.
float SymbolWidth(Icon icon, float size);
// `style`, or as much smaller as it takes to fit, down to `least` of its size.
Style Shrunk(std::string_view text, Style style, float width, float least);

// The smoke, or without the graphics card for it, a still wash of the accent.
void SmokeBehind(Ui& ui, const Box& view, float intensity = 1);

// While there is one, what is drawn is without colour and faded, for what isn't on the music server.
class Missing {
public:
  explicit Missing(bool missing);
  ~Missing();
  Missing(const Missing&) = delete;

private:
  const bool missing_;
  Group group_;
};
inline constexpr const char* kNotOnServer = "Not on your server yet";

// --- Buttons ----------------------------------------------------------------------------------------

float PillWidth(const char* label, Icon icon);
bool Pill(const char* id, ImVec2 at, const char* label, Icon icon, bool primary = false, bool enabled = true); // 32 high
// Pills in a row, 10 apart.
class Pills {
public:
  explicit Pills(Flow& flow) : at_{flow.x, flow.y} { flow.y += S(look::layout::kHit); }
  bool Add(const char* label, Icon icon, bool primary = false);
  ImVec2 At() const { return at_; }

private:
  ImVec2 at_;
};
bool OutlinePill(const char* id, ImVec2 at, const char* label); // 36 high
float OutlinePillWidth(const char* label);
// Only a symbol, 32 across, with a dot under it while it is on.
struct IconLook { float size = 19, opacity = look::ink::kBody; bool on = false, enabled = true; };
bool IconButton(const char* id, ImVec2 center, Icon icon, const IconLook& look = {});
// The round play button in the corner of a card's cover. It is pressed before the cover under it is, and drawn
// after.
Touch PressBadge(const Box& cover);
void DrawBadge(Ui& ui, const Box& cover, const Touch& touch, bool playing, bool glass = true);
// A word that is a link.
bool TextLink(const char* id, ImVec2 at, std::string_view text, const Style& style, ImU32 color, float width = FLT_MAX);

// The rounded filters under a heading. Returns the one that was picked, or `chosen`.
struct Chips { bool compact = false; float inset = 0; bool show = false; }; // points of room at each end; `show` brings the chosen one into view
int ChipBar(const char* id, const Box& view, const std::vector<const char*>& titles, int chosen, Scrolled& scroll, const Chips& look = {});

// --- Headings and notes -----------------------------------------------------------------------------

void PageHeader(Flow& flow, const std::string& title, const std::string& subtitle = {}, bool greeting = false);
struct Heading {
  std::string title, subtitle, link;
  bool chevron = false; // the title itself leads somewhere
  float size = look::layout::kSectionTitle;
};
bool SectionHeader(Flow& flow, const Heading& heading);
void TrackedCaption(Flow& flow, std::string_view text, float opacity = look::ink::kFaint);
void Skeleton(Flow& flow, int rows);
bool ErrorBlock(Flow& flow, const char* message); // true when Try again is pressed
void EmptyState(Flow& flow, Icon icon, const std::string& title, const std::string& message);
// Where there is nothing on the music server: says to add one if there isn't, and otherwise `message`.
void NothingOnServer(Ui& ui, Flow& flow, const char* message, bool compact = false);
void HiddenSongs(Flow& flow, size_t count); // how many songs a list leaves out
void ServerListPending(Ui& ui, Flow& flow);
void Quiet(Flow& flow, const std::string& text); // a line of muted text
// "Syncing", "Offline" and so on, ending at `right`; nothing when all is well.
void SyncStatus(Ui& ui, float right, float middle, float width);

// --- Songs ------------------------------------------------------------------------------------------

struct EntryRef { Uuid playlist, entry; }; // a song's place in a playlist
std::vector<MenuItem> SongMenu(Ui& ui, const Song& song, const std::optional<EntryRef>& entry = {});
// The "…" beside a song, 32 across.
void SongOptions(Ui& ui, const Box& box, const Song& song, bool upright, const std::optional<EntryRef>& entry = {});

struct RowLook { bool artwork = true, trackNumbers = false; std::optional<EntryRef> entry; };
float SongRowHeight(const Song& song, float width, const RowLook& look);
Touch SongRow(Ui& ui, const Box& box, const Song& song, size_t index, const RowLook& look);
// The songs one under another, with a heading for each disc when they go by track number.
struct TableLook { bool artwork = true, trackNumbers = false; size_t limit = 1000; };
void SongTable(Ui& ui, Flow& flow, Rows& rows, const std::vector<Song>& songs, const TableLook& look, const std::function<void(int)>& play);
// Any of `count` places in a list, for Shuffle to start from.
int AnyOf(size_t count);
// Play and Shuffle for a page of songs, and what they do.
void PlayAndShuffle(Ui& ui, Flow& flow, const std::vector<Song>& songs);
// Putting the songs of a list in another order by dragging them.
class Reorder {
public:
  // For each of the list's rows as it is drawn, and whether it is the one being dragged.
  bool Row(size_t index, const Box& box, const Touch& touch);
  // After the last: draws `song` under the pointer and a line where it would go, and scrolls near the edges.
  // Says what moved where when it is let go: `to` is the place it goes before, `count` being the end.
  struct Move { int from, to; };
  std::optional<Move> End(const Box& view, Scrolled& scroll, size_t count, const std::vector<Song>& songs);
  bool Dragging() const { return from_ >= 0; }

private:
  int from_ = -1, to_ = -1;
  float held_ = 0, above_ = 0, below_ = 0; // where in the row it was taken, and the edges the line goes between
  Box row_{};
};
// "For you": columns of four that go sideways, the next one peeking in.
void QuickPicks(Ui& ui, Flow& flow, Scrolled& scroll, const std::vector<Song>& songs, const std::function<void(int)>& play);

// --- Albums, playlists, artists and genres -----------------------------------------------------------

// As many columns of at least `least` points as fit, never wider than `most`.
struct Columns {
  int count = 1;
  float width = 0, gap = 0; // pixels
  static Columns Fit(float width, float least, float most, float gap);
  float At(int column) const { return (float)column * (width + gap); }
  size_t RowsOf(size_t items) const { return (items + (size_t)count - 1) / (size_t)count; }
};
float AlbumCardHeight(const Album& album, float width);
void AlbumCard(Ui& ui, const Box& box, const Album& album, bool dimsMissing);
void AlbumGrid(Ui& ui, Flow& flow, Rows& rows, const std::vector<Album>& albums, bool dimsMissing = false);
void AlbumShelf(Ui& ui, Flow& flow, Scrolled& scroll, const std::vector<Album>& albums);
void PlaylistShelf(Ui& ui, Flow& flow, Scrolled& scroll);
void PlaylistRow(Ui& ui, Flow& flow, const Playlist& playlist, bool menu);
// Liked Songs, Playlists and Recently Played, as pictures.
void LibraryCards(Ui& ui, Flow& flow);
void ArtistChip(Ui& ui, const Box& box, const ArtistRef& artist); // 32 high
float ArtistChipWidth(const ArtistRef& artist);
void GenreGrid(Ui& ui, Flow& flow, size_t limit = SIZE_MAX);
// Something that goes sideways, to the edges of the page. `draw(i, box)` draws one of `count`.
void Shelf(Flow& flow, Scrolled& scroll, const char* id, size_t count, float width, float height, const std::function<void(size_t, const Box&)>& draw, bool stops = false);
// The server's albums as the cards take them.
std::vector<Album> AsAlbums(const ServerIndex::AlbumList& list);

} // namespace som::ui
