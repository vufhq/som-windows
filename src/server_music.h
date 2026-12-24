#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "model.h"

namespace som {

// IDs for what is on the listener's music server, made from the server's own so the catalog's rows,
// likes and playlists can hold them. Always negative, which no iTunes ID is, and the same every time
// for the same server ID, on every platform.
namespace server_id {
int64_t Song(std::string_view id);
int64_t Album(std::string_view id);
int64_t Artist(std::string_view id);
inline bool IsServer(int64_t id) { return id < 0; }
}

// A cover on the server, kept in a song's artwork field as som-server-cover:<id>. It isn't a web
// address, so the server's address and key are never part of a song, a playlist or library.json.
namespace server_cover {
inline constexpr std::string_view kPrefix = "som-server-cover:";
std::string Artwork(const std::string& coverId); // empty for no cover
std::string Id(const std::string& artwork);      // empty when it isn't one of the server's
}

// An album on the server, with its songs in disc and track order.
struct ServerAlbum {
  int64_t id = 0;
  std::string title, artist;
  int64_t artistId = 0;
  std::optional<int> year;
  std::string genre, artwork;
  std::vector<Song> songs;

  double Duration() const;
  Album AsAlbum() const; // as the catalog shapes one, for album cards
};

struct ServerArtist {
  int64_t id = 0;
  std::string name;
  std::vector<int64_t> albums, appearsOn; // those they're the album artist of, and others they're on
  int songCount = 0;
  ArtistRef Ref() const { return {id, name, {}}; }
};

// A genre as the server's tags name it: "Hip-Hop" and "Hip Hop" are one.
struct ServerGenre {
  std::string id; // the name, normalized, so it is the same on every load
  std::string name;
  std::vector<int64_t> albums; // newest first
  int songCount = 0;
};

struct ServerDecade {
  int id = 0; // its first year
  std::vector<int64_t> albums; // newest first
  std::string Name() const { return std::to_string(id) + "s"; }
};

} // namespace som
