#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include "model.h"

namespace som {

struct Uuid {
  std::array<uint8_t, 16> bytes{};
  static Uuid New();
  static std::optional<Uuid> Parse(std::string_view s);
  std::string Str() const;   // capitals, as Swift writes it
  std::string Lower() const; // as Postgres writes it
  auto operator<=>(const Uuid&) const = default;
};

using Date = double; // seconds since 1970

struct PlaylistEntry {
  Uuid id;
  double position = 0;
  Song song;
  Date addedAt = 0;
  bool operator==(const PlaylistEntry&) const = default;
};

// A listener's playlist. It belongs to their som account and syncs through Supabase.
struct Playlist {
  Uuid id;
  std::string name, description;
  Date createdAt = 0, updatedAt = 0;
  std::vector<PlaylistEntry> entries; // in play order (ascending position)
  bool operator==(const Playlist&) const = default;

  std::vector<Song> Songs() const;
  double Duration() const;
  bool Contains(int64_t songId) const;
  // Covers for the mosaic: the first four different albums among the songs `shown`.
  std::vector<Song> CoverSongs(const std::function<bool(const Song&)>& shown) const;

  static constexpr size_t kMaxName = 100, kMaxDescription = 300;
  // Trimmed and within the server's limit; nothing when nothing is left.
  static std::optional<std::string> CleanName(std::string_view raw);
  static std::string CleanDescription(std::string_view raw);
};

// One edit to the listener's playlists. Edits apply here at once and wait in a queue until the server
// has them. Each carries IDs made on this PC, so sending one twice changes nothing the second time.
struct PlaylistChange {
  struct Create { Uuid id; std::string name, description; Date at; bool operator==(const Create&) const = default; };
  struct Rename { Uuid id; std::string name, description; bool operator==(const Rename&) const = default; };
  struct Delete { Uuid id; bool operator==(const Delete&) const = default; };
  struct Add { Uuid playlist; std::vector<PlaylistEntry> entries; bool operator==(const Add&) const = default; };
  struct Remove { Uuid playlist; std::vector<Uuid> entries; bool operator==(const Remove&) const = default; };
  struct Move { Uuid playlist, entry; double position; bool operator==(const Move&) const = default; };
  std::variant<Create, Rename, Delete, Add, Remove, Move> what;
  bool operator==(const PlaylistChange&) const = default;

  Uuid PlaylistId() const;
  // An edit that no longer fits (its playlist was deleted on another device) changes nothing.
  void Apply(std::vector<Playlist>& playlists, Date now) const;
};

// Entries are ordered by a fractional position, so moving one rewrites one row instead of the whole
// playlist, and two devices reordering at once each keep their own moves.
namespace playlist_order {
inline constexpr double kMinimumGap = 1e-9; // below this a move renumbers the whole playlist
struct Moved { Uuid id; double position; bool operator==(const Moved&) const = default; };
bool InOrder(const PlaylistEntry& a, const PlaylistEntry& b);
// Positions for `count` new entries after the last one.
std::vector<double> Appending(size_t count, const std::vector<PlaylistEntry>& entries);
// The changes that move the entries at `source` so they come before the one now at `destination`
// (the count of entries, for the end). Usually only the moved ones change.
std::vector<Moved> Moves(const std::vector<PlaylistEntry>& entries, const std::vector<int>& source, int destination);
}

} // namespace som

template <> struct std::hash<som::Uuid> {
  size_t operator()(const som::Uuid& u) const noexcept {
    size_t h = 0xcbf29ce484222325ull;
    for (uint8_t b : u.bytes) h = (h ^ b) * 0x100000001b3ull;
    return h;
  }
};
