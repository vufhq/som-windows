#pragma once
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "player.h"

namespace som {

// What the listener did with one song: skipped it, heard some of it, or heard it out.
struct ListenEvent {
  enum class Outcome { Skipped, Partial, Completed };
  int64_t songId = 0, artistId = 0;
  std::string genre;
  double at = 0; // seconds since 1970
  double listened = 0;
  Outcome outcome = Outcome::Partial;
  // Autoplay's picks are kept apart, so recommendations don't learn from their own guesses.
  Player::Origin origin = Player::Origin::Chosen;
  bool operator==(const ListenEvent&) const = default;
};

// The listener's recent plays on this PC, for recommendations: skips, completions, and which songs
// autoplay chose. Kept in its own file (listening.json), never in library.json, and never sent anywhere.
class ListeningLog {
public:
  static constexpr size_t kLimit = 2000;          // the most events kept; older ones are dropped
  static constexpr double kSkipBefore = 30;       // left within this many seconds, a song counts as skipped
  static constexpr double kCompleteAt = 0.8;      // heard this share of a song, it counts as heard out
  static constexpr double kSessionGap = 30 * 60;  // a pause this long starts a new listening session

  // Kept in memory only when `path` is empty.
  explicit ListeningLog(std::wstring path = {}, std::function<double()> now = {});

  const std::vector<ListenEvent>& Events() const { return events_; }
  void Record(const Player::Played& played);
  void Clear();
  std::vector<int64_t> RecentSongIds(size_t count) const; // newest first, each once
  // The latest thing the listener did with this song, if they've played it.
  std::optional<ListenEvent::Outcome> LastOutcome(int64_t songId) const;

  static ListenEvent::Outcome OutcomeOf(double listened, double duration, bool finished);
  // Plays grouped into sessions: a gap longer than `gap` between two plays starts a new one.
  static std::vector<std::vector<ListenEvent>> Sessions(const std::vector<ListenEvent>& events, double gap = kSessionGap);

private:
  void Save() const;
  const std::wstring path_;
  const std::function<double()> now_;
  std::vector<ListenEvent> events_;
};

// Songs and artists the listener said they're not interested in (hidden.json). For you and autoplay never
// pick them; nothing else changes, and they can still be searched and played.
class Blocklist {
public:
  struct Entry { int64_t id = 0; std::string name; bool operator==(const Entry&) const = default; };

  explicit Blocklist(std::wstring path = {});

  const std::vector<Entry>& Songs() const { return songs_; }
  const std::vector<Entry>& Artists() const { return artists_; }
  const std::set<int64_t>& SongIds() const { return songIds_; }
  const std::set<int64_t>& ArtistIds() const { return artistIds_; }
  bool Empty() const { return songs_.empty() && artists_.empty(); }
  bool Blocks(const Song& song) const;

  void HideSong(const Song& song);
  void HideArtistOf(const Song& song);
  void UnhideSong(int64_t id);
  void UnhideArtist(int64_t id);
  void Clear();

private:
  void Changed(); // brings the ID sets up to date, and saves
  void Index();
  const std::wstring path_;
  std::vector<Entry> songs_, artists_;
  std::set<int64_t> songIds_, artistIds_;
};

} // namespace som
