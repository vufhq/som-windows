#pragma once
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>
#include "async.h"
#include "catalog.h"
#include "library.h"
#include "player.h"
#include "playlist_store.h"
#include "recommender.h"
#include "server_index.h"

namespace som {

// Keeps the music going: when the queue is about to run out, it picks similar songs and adds them to the
// end of Up Next.
//
// It refills early (when a song starts with two or fewer after it), asks the recommender for a batch seeded
// from what is playing, and falls back to liked and playlist songs, then the chart, when the catalog is slow
// or unreachable, so playback never dead-ends. Only songs on the listener's music server are picked. Off in
// Settings, the queue just stops.
class Autoplay {
public:
  static constexpr size_t kRanked = 20; // songs are ranked from the candidates…
  static constexpr size_t kBatch = 10;  // …and this many are added at a time, so skips shape the next batch
  static constexpr size_t kMaxSeeds = 5;
  static constexpr double kTimeout = 8; // after this long, the catalog's answer is abandoned for the fallback

  struct Sources {
    Player& player;
    Catalog& catalog;
    const MusicLibrary& library;
    const PlaylistStore& playlists;
    const ListeningLog& log;
    const Blocklist& blocklist;
    const ServerIndex& server;
  };
  Autoplay(Sources from, bool enabled, double timeout = kTimeout) : from_(from), enabled_(enabled), timeout_(timeout) {}
  Autoplay(const Autoplay&) = delete;

  bool Enabled() const { return enabled_; }
  bool Fetching() const { return fetching_; } // a batch is being picked
  void SetEnabled(bool enabled);              // the caller saves the setting
  void Refill();                              // the player says the queue is running low

private:
  using Candidates = std::optional<std::vector<recommender::Candidate>>;
  Task<void> Fetch(int id, int generation, std::weak_ptr<int> alive);
  Task<std::vector<Song>> NextBatch(std::weak_ptr<int> alive);
  std::vector<Song> PickSeeds() const;
  // The seed and neighbour artists' popular songs in one lookup, and the seeds' top genres' charts.
  // Nothing when the catalog didn't answer in time.
  Task<Candidates> FetchCandidates(std::vector<Song> seeds, std::map<int64_t, double> neighbors);

  const Sources from_;
  bool enabled_, fetching_ = false;
  const double timeout_;
  int fetchId_ = 0;
  std::shared_ptr<int> alive_ = std::make_shared<int>(); // for answers that come after this has gone
};

// Home's "For you": candidates from the catalog (the listener's top artists' popular songs, their top
// genres' charts and the main chart) that are on the music server, and the top artists' songs on the server
// itself, ranked on this PC.
class ForYou {
public:
  static constexpr size_t kSize = 24;
  // Each top artist's popular songs asked for: plenty, as only those on the server are kept.
  static constexpr int kPerArtist = 25;

  explicit ForYou(Autoplay::Sources from) : from_(from) {}
  ForYou(const ForYou&) = delete;
  ~ForYou() { building_.Cancel(); }

  const std::vector<Song>& Songs() const { return songs_; }
  Load GetState() const { return state_; }
  // Rebuilds when what it is based on has changed (new likes, plays, playlist songs, the chart arriving, or
  // the server's list of songs), or when asked to.
  void RefreshIfNeeded(bool force = false);

private:
  Task<void> Build(CancelToken cancel);
  std::vector<int64_t> Basis() const;

  const Autoplay::Sources from_;
  std::vector<Song> songs_;
  Load state_ = Load::Idle;
  std::vector<int64_t> basis_;
  CancelToken building_;
};

} // namespace som
