#include "autoplay.h"
#include <algorithm>
#include <random>
#include "genre.h"
#include "lyrics.h"

namespace som {

using recommender::Candidate;
using Source = Candidate::Source;

namespace {

std::vector<Song> PlaylistSongs(const PlaylistStore& playlists) {
  std::vector<Song> out;
  for (const Playlist& p : playlists.Playlists()) for (const PlaylistEntry& e : p.entries) out.push_back(e.song);
  return out;
}

void Append(std::vector<Song>& to, const std::vector<Song>& more) { to.insert(to.end(), more.begin(), more.end()); }

} // namespace

// --- Autoplay ---------------------------------------------------------------------------------------

void Autoplay::SetEnabled(bool enabled) {
  enabled_ = enabled;
  if (enabled) return Refill();
  ++fetchId_;
  fetching_ = false;
  from_.player.RemoveQueuedAutoplay();
}

void Autoplay::Refill() {
  const Player& player = from_.player;
  if (!enabled_ || fetching_ || player.Repeat() != Player::RepeatMode::Off || !player.Current() || player.RemainingCount() > Player::kRefillThreshold) return;
  fetching_ = true;
  async::Spawn([this, id = ++fetchId_, generation = player.ListGeneration(), alive = std::weak_ptr<int>(alive_)]() -> Task<void> {
    if (!alive.expired()) co_await Fetch(id, generation, alive);
  });
}

Task<void> Autoplay::Fetch(int id, int generation, std::weak_ptr<int> alive) {
  if (id != fetchId_) co_return;
  const std::vector<Song> songs = co_await NextBatch(alive);
  // Turned off (and maybe on again) meanwhile: a newer fetch owns the state now.
  if (alive.expired() || id != fetchId_) co_return;
  fetching_ = false;
  if (!enabled_ || from_.player.Repeat() != Player::RepeatMode::Off) co_return;
  // The listener started something else meanwhile: these were picked for the old list.
  if (generation != from_.player.ListGeneration()) Refill();
  else from_.player.AppendAutoplay(songs);
}

Task<std::vector<Song>> Autoplay::NextBatch(std::weak_ptr<int> alive) {
  Player& player = from_.player;
  recommender::Continuation input;
  input.seeds = PickSeeds();
  const auto queued = player.Queue();
  input.lastArtist = !queued.empty() ? queued.back().song.artistId : player.Current() ? player.Current()->artistId : 0;
  for (const auto& item : queued) input.exclude.insert(item.song.id);
  if (player.Current()) input.exclude.insert(player.Current()->id);
  const auto played = player.PlayedSongs();
  for (size_t i = 0; i < played.size() && i < 100; ++i) input.exclude.insert(played[i].id);
  for (const int64_t id : from_.log.RecentSongIds(100)) input.exclude.insert(id);
  const auto& recent = from_.library.Recent();
  for (size_t i = 0; i < recent.size() && i < 25; ++i) input.exclude.insert(recent[i].id);

  const std::vector<Song> playlistSongs = PlaylistSongs(from_.playlists);
  input.signals = recommender::SignalsFrom(from_.log.Events());
  input.taste = recommender::TasteOf(from_.library.Liked(), recent, playlistSongs, input.signals);
  input.familiar = from_.library.Liked();
  Append(input.familiar, playlistSongs);
  std::set<int64_t> seedArtists;
  for (const Song& seed : input.seeds) if (seed.artistId) seedArtists.insert(seed.artistId);
  std::vector<std::vector<int64_t>> baskets;
  for (const Playlist& p : from_.playlists.Playlists()) {
    auto& basket = baskets.emplace_back();
    for (const PlaylistEntry& e : p.entries) basket.push_back(e.song.artistId);
  }
  baskets.insert(baskets.end(), input.signals.sessionArtists.begin(), input.signals.sessionArtists.end());
  input.neighbors = recommender::ArtistNeighbors(seedArtists, baskets);

  auto candidates = co_await FetchCandidates(input.seeds, input.neighbors);
  if (alive.expired()) co_return std::vector<Song>();
  const auto playable = [&](const Song& song) { return player.IsPlayable(song); };
  const std::set<int64_t>&hiddenSongs = from_.blocklist.SongIds(), &hiddenArtists = from_.blocklist.ArtistIds();
  std::vector<Song> picked;
  if (candidates) {
    std::erase_if(*candidates, [&](const Candidate& c) { return !playable(c.song); }); // only what the listener's server has can play
    input.candidates = std::move(*candidates);
    input.hiddenSongs = hiddenSongs;
    input.hiddenArtists = hiddenArtists;
    picked = recommender::Continue(input, kRanked);
    if (picked.size() > kBatch) picked.resize(kBatch);
  }
  // Too little to go on, or the catalog didn't answer in time.
  if (picked.size() < 3) {
    std::vector<Song> familiar = input.familiar, chart = from_.catalog.Top().songs;
    std::erase_if(familiar, [&](const Song& s) { return !playable(s); });
    std::erase_if(chart, [&](const Song& s) { return !playable(s); });
    std::set<int64_t> have;
    for (const Song& s : picked) have.insert(s.id);
    for (Song& s : recommender::Fallback(std::move(familiar), chart, input.exclude, hiddenSongs, hiddenArtists, input.lastArtist, kBatch))
      if (picked.size() < kBatch && !have.contains(s.id)) picked.push_back(std::move(s));
  }
  co_return picked;
}

// Up to five seeds: what is playing now, the last songs heard (not skipped), and the rest at random from
// the album, playlist or selection the listener chose.
std::vector<Song> Autoplay::PickSeeds() const {
  std::vector<Song> seeds;
  const auto add = [&](const Song& song) {
    if (song.id && seeds.size() < kMaxSeeds && std::none_of(seeds.begin(), seeds.end(), [&](const Song& s) { return s.id == song.id; })) seeds.push_back(song);
  };
  if (from_.player.Current()) add(*from_.player.Current());
  const auto played = from_.player.PlayedSongs();
  for (size_t i = 0; i < played.size() && i < 6; ++i)
    if (seeds.size() < 3 && from_.log.LastOutcome(played[i].id) != ListenEvent::Outcome::Skipped) add(played[i]);
  auto chosen = from_.player.ChosenSongs();
  std::shuffle(chosen.begin(), chosen.end(), std::mt19937(std::random_device{}()));
  for (const Song& song : chosen) if (!from_.blocklist.Blocks(song)) add(song);
  return seeds;
}

Task<Autoplay::Candidates> Autoplay::FetchCandidates(std::vector<Song> seeds, std::map<int64_t, double> neighbors) {
  std::vector<int64_t> artists;
  const auto has = [&](int64_t id) { return std::find(artists.begin(), artists.end(), id) != artists.end(); };
  for (const Song& seed : seeds) if (seed.artistId && !has(seed.artistId)) artists.push_back(seed.artistId);
  std::vector<std::pair<int64_t, double>> close(neighbors.begin(), neighbors.end());
  std::stable_sort(close.begin(), close.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
  for (const auto& [id, score] : close) if (artists.size() < 8 && !from_.blocklist.ArtistIds().contains(id)) artists.push_back(id);

  // The same artists' songs on the server, which needs no network and covers artists the catalog doesn't know.
  std::map<int64_t, std::string> names;
  for (const Song& s : seeds) names.emplace(s.artistId, s.artist);
  for (const Song& s : from_.player.ChosenSongs()) names.emplace(s.artistId, s.artist);
  // What has come in so far, so running out of time keeps it.
  struct Gathered { std::vector<Candidate> list; bool answered = false, over = false; async::Promise<> done; };
  const auto gathered = std::make_shared<Gathered>();
  for (const int64_t id : artists) {
    const ServerArtist* artist = from_.server.ArtistWith(id);
    const auto name = names.find(id);
    recommender::AddCandidates(gathered->list, from_.server.SongsByArtistNamed(artist ? artist->name : name == names.end() ? "" : lyrics::LeadArtist(name->second), 10), Source::Artist);
  }
  gathered->answered = !gathered->list.empty();
  std::erase_if(artists, server_id::IsServer); // the catalog only knows its own artists

  std::map<int, int> genreCounts;
  for (const Song& seed : seeds) if (const MusicGenre* genre = MusicGenre::Matching(seed.genre)) ++genreCounts[genre->id];
  std::vector<std::pair<int, int>> genres(genreCounts.begin(), genreCounts.end());
  std::stable_sort(genres.begin(), genres.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
  if (genres.size() > 2) genres.resize(2);

  async::Spawn([gathered, artists, genres, &catalog = from_.catalog, alive = std::weak_ptr<int>(alive_)]() -> Task<void> {
    if (!artists.empty() && !alive.expired()) {
      const auto byArtist = co_await catalog.TopSongs(artists, 10);
      if (byArtist && !gathered->over) {
        gathered->answered = true;
        for (const auto& [id, list] : *byArtist) recommender::AddCandidates(gathered->list, list, Source::Artist);
      }
    }
    for (const auto& [id, count] : genres) {
      if (gathered->over || alive.expired()) break;
      const auto chart = co_await catalog.GenreChart(id);
      if (chart && !gathered->over) {
        gathered->answered = true;
        recommender::AddCandidates(gathered->list, *chart, Source::Genre);
      }
    }
    if (!std::exchange(gathered->over, true)) gathered->done.Resolve();
  });
  const auto timer = async::After(timeout_, [gathered] { if (!std::exchange(gathered->over, true)) gathered->done.Resolve(); });
  co_await gathered->done.GetTask();
  async::CancelTimer(timer);
  if (!gathered->answered) co_return Candidates();
  co_return Candidates(std::move(gathered->list));
}

// --- For you ----------------------------------------------------------------------------------------

std::vector<int64_t> ForYou::Basis() const {
  std::vector<int64_t> basis;
  const auto ids = [&](const std::vector<Song>& songs, size_t most) { for (size_t i = 0; i < songs.size() && i < most; ++i) basis.push_back(songs[i].id); basis.push_back(0); };
  basis.push_back((int64_t)from_.blocklist.Songs().size());
  basis.push_back((int64_t)from_.blocklist.Artists().size());
  ids(from_.library.Liked(), 40);
  ids(from_.library.Recent(), 20);
  size_t room = 60;
  for (const Playlist& p : from_.playlists.Playlists()) for (const PlaylistEntry& e : p.entries) if (room) { basis.push_back(e.song.id); --room; }
  basis.push_back((int64_t)from_.catalog.Top().songs.size());
  basis.push_back(from_.server.Revision());
  basis.push_back(from_.server.GetState() == ServerIndex::State::NotSetUp);
  return basis;
}

void ForYou::RefreshIfNeeded(bool force) {
  auto basis = Basis();
  if (!force && basis == basis_ && state_ != Load::Failed) return;
  basis_ = std::move(basis);
  building_.Cancel();
  building_ = CancelToken::Make();
  async::Spawn([this, cancel = building_]() -> Task<void> { if (!cancel.Cancelled()) co_await Build(cancel); });
}

Task<void> ForYou::Build(CancelToken cancel) {
  if (songs_.empty()) state_ = Load::Loading;
  Catalog& catalog = from_.catalog;
  const ServerIndex& server = from_.server;
  catalog.LoadTopIfNeeded();
  // Autoplay's picks count for less than the listener's own choices, and skips count against.
  const auto signals = recommender::SignalsFrom(from_.log.Events());
  const std::vector<Song> playlistSongs = PlaylistSongs(from_.playlists);
  const auto taste = recommender::TasteOf(from_.library.Liked(), from_.library.Recent(), playlistSongs, signals);
  std::vector<int64_t> artists = recommender::TopArtists(taste, 8);
  std::vector<int> genres;
  for (const std::string& name : recommender::TopGenres(taste, 4)) {
    const MusicGenre* genre = MusicGenre::Matching(name);
    if (genre && std::find(genres.begin(), genres.end(), genre->id) == genres.end()) genres.push_back(genre->id);
  }
  if (genres.size() > 3) genres.resize(3);
  const std::set<int64_t> hiddenSongs = from_.blocklist.SongIds(), hiddenArtists = from_.blocklist.ArtistIds();

  // The top artists' songs on the server, including artists the catalog doesn't know. These count toward
  // the artist as the listener knows them.
  std::vector<Candidate> candidates;
  std::map<int64_t, std::string> names;
  for (const auto* list : {&from_.library.Liked(), &from_.library.Recent(), &playlistSongs}) for (const Song& s : *list) if (s.artistId) names.emplace(s.artistId, s.artist);
  for (const int64_t id : artists) {
    const ServerArtist* artist = server.ArtistWith(id);
    const auto named = names.find(id);
    const std::string name = artist ? artist->name : named == names.end() ? "" : named->second;
    std::vector<Song> songs = server.SongsByArtistNamed(name, kPerArtist);
    if (songs.empty()) songs = server.SongsByArtistNamed(lyrics::LeadArtist(name), kPerArtist);
    recommender::AddCandidates(candidates, songs, Source::Artist, id);
  }
  // Their popular songs in the catalog, for the artists it knows.
  std::erase_if(artists, server_id::IsServer);
  if (!artists.empty()) {
    const auto byArtist = co_await catalog.TopSongs(artists, kPerArtist);
    if (cancel.Cancelled()) co_return;
    if (byArtist) for (const auto& [id, list] : *byArtist) recommender::AddCandidates(candidates, list, Source::Artist);
  }
  for (const int id : genres) {
    const auto chart = co_await catalog.GenreChart(id);
    if (cancel.Cancelled()) co_return;
    if (chart) recommender::AddCandidates(candidates, *chart, Source::Genre);
  }
  recommender::AddCandidates(candidates, catalog.Top().songs, Source::Chart);

  // Nothing came back (offline, say): the last picks stay.
  const bool fetched = !candidates.empty();
  std::erase_if(candidates, [&](const Candidate& c) {
    const auto skips = signals.skipsBySong.find(c.song.id);
    return hiddenSongs.contains(c.song.id) || hiddenArtists.contains(c.song.artistId) || (skips != signals.skipsBySong.end() && skips->second >= 2) ||
           !server.IsOnServer(c.song);
  });
  if (fetched) songs_ = recommender::Rank(candidates, taste, kSize);
  state_ = fetched || !songs_.empty() ? Load::Ready : catalog.Top().songsState == Load::Loading ? Load::Loading : Load::Failed;
}

} // namespace som
