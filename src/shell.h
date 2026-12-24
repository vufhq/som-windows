#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "playlist.h"

namespace som {

class PlaylistStore;

// A page opened from another one.
struct Route {
  enum class Kind {
    Album, Artist, // from the catalog, or the music server when the ID is one of its own
    Playlist,
    ServerGenre, // one of the music server's genres, by ServerGenre::id
    Decade,      // one decade's albums on it, by its first year
    Liked, Recent, Playlists,
    ServerAlbums, ServerArtists, // every one on the music server
  };
  Kind kind = Kind::Liked;
  int64_t id = 0;
  Uuid playlist;
  std::string genre;
  bool operator==(const Route&) const = default;

  static Route Album(int64_t id) { return {Kind::Album, id}; }
  static Route Artist(int64_t id) { return {Kind::Artist, id}; }
  static Route Of(const Uuid& playlist) { return {Kind::Playlist, 0, playlist}; }
  static Route Genre(std::string id) { return {Kind::ServerGenre, 0, {}, std::move(id)}; }
  static Route Decade(int year) { return {Kind::Decade, year}; }
};

// What the window shows: a section of the sidebar with the pages opened from it, the side panel and the
// full player. Shortcuts, the menu and the screens all drive it.
class Shell {
public:
  struct Section {
    enum class Kind { Home, Explore, Search, Liked, Recent, Albums, Artists, Playlist };
    Kind kind = Kind::Home;
    Uuid playlist;
    bool operator==(const Section&) const = default;
    const char* Title() const;
    static Section Of(const Uuid& playlist) { return {Kind::Playlist, playlist}; }
  };
  // In the order Ctrl+1 to Ctrl+7 open them.
  static constexpr std::array kFixed = {Section::Kind::Home, Section::Kind::Explore, Section::Kind::Search, Section::Kind::Liked, Section::Kind::Recent, Section::Kind::Albums, Section::Kind::Artists};

  enum class Panel { Lyrics, Queue };
  static const char* Title(Panel panel) { return panel == Panel::Lyrics ? "Lyrics" : "Up next"; }

  const Section& Current() const { return section_; }
  // Each section keeps the pages opened in it, and shows them again when it is next opened.
  void Show(const Section& section);
  void Show(Section::Kind kind) { Show(Section{kind, {}}); }
  int Visit() const { return visit_; } // bumped each time a section is opened, so its pages start afresh

  const std::vector<Route>& Path() const;
  void Push(Route route);
  bool CanGoBack() const { return !Path().empty(); }
  void Back();
  bool CanGoForward() const { return !forward_.empty(); }
  void Forward();

  Panel panel = Panel::Lyrics;
  bool panelOpen = false, fullPlayerOpen = false;
  bool fullPlayerQueue = false; // Up next is on the full player's right, rather than the lyrics
  void Toggle(Panel target);

  // A playlist deleted here or on another device closes its section.
  void PlaylistsChanged(const PlaylistStore& playlists);

private:
  struct Hash { size_t operator()(const Section& s) const { return std::hash<Uuid>{}(s.playlist) ^ (size_t)s.kind * 0x9E3779B97F4A7C15ull; } };
  Section section_;
  int visit_ = 0;
  std::unordered_map<Section, std::vector<Route>, Hash> paths_;
  std::vector<Route> forward_; // pages gone back from, the nearest last
};

} // namespace som
