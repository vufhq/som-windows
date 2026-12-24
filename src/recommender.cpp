#include "recommender.h"
#include <algorithm>
#include <cmath>
#include <random>
#include "lyrics.h"
#include "text.h"

namespace som::recommender {
namespace {

template <class Key, class Value> Value At(const std::map<Key, Value>& map, const Key& key) {
  const auto it = map.find(key);
  return it == map.end() ? Value{} : it->second;
}

template <class Key, class Value> Value Largest(const std::map<Key, Value>& map) {
  Value most{};
  for (const auto& [key, value] : map) most = std::max(most, value);
  return most;
}

// Highest first; equals in the order of their keys, which is the map's.
template <class Key> std::vector<Key> Strongest(const std::map<Key, double>& map, size_t limit, bool positive) {
  std::vector<std::pair<Key, double>> all;
  for (const auto& entry : map) if (!positive || entry.second > 0) all.emplace_back(entry);
  std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
  std::vector<Key> out;
  for (size_t i = 0; i < all.size() && i < limit; ++i) out.push_back(all[i].first);
  return out;
}

double Popularity(const Candidate& c) { return c.listLength > 1 ? 1 - (double)c.rank / c.listLength : 1; }

} // namespace

std::string TitleKey(const Song& song) { return text::Lower(lyrics::CleanTitle(song.title)) + "|" + text::Lower(lyrics::LeadArtist(song.artist)); }

void AddCandidates(std::vector<Candidate>& to, const std::vector<Song>& list, Candidate::Source source, std::optional<int64_t> artist) {
  for (size_t i = 0; i < list.size(); ++i) to.push_back({list[i], source, (int)i, (int)list.size(), artist});
}

Signals SignalsFrom(const std::vector<ListenEvent>& events) {
  using Outcome = ListenEvent::Outcome;
  using Origin = Player::Origin;
  Signals signals;
  std::set<int64_t> chosen, autoplayed;
  for (const ListenEvent& event : events) {
    if (event.outcome == Outcome::Skipped) {
      ++signals.skipsBySong[event.songId];
      if (event.artistId) ++signals.skipsByArtist[event.artistId];
    }
    if (event.origin == Origin::Autoplay) { autoplayed.insert(event.songId); continue; }
    chosen.insert(event.songId);
    if (event.outcome == Outcome::Completed && event.artistId) ++signals.completionsByArtist[event.artistId];
  }
  for (const int64_t id : autoplayed) if (!chosen.contains(id)) signals.autoplayOnly.insert(id);
  // Autoplay's own picks are left out, so its guesses never become evidence for themselves.
  for (const auto& session : ListeningLog::Sessions(events)) {
    std::set<int64_t> seen;
    std::vector<int64_t> artists;
    for (const ListenEvent& e : session)
      if (e.origin == Origin::Chosen && e.outcome != Outcome::Skipped && e.artistId && seen.insert(e.artistId).second) artists.push_back(e.artistId);
    if (artists.size() > 1) signals.sessionArtists.push_back(std::move(artists));
  }
  return signals;
}

Taste TasteOf(const std::vector<Song>& liked, const std::vector<Song>& recent, const std::vector<Song>& playlists, const Signals& signals) {
  Taste taste;
  const auto count = [&](const Song& song, double weight) {
    if (!song.id) return;
    if (taste.known.insert(song.id).second) taste.knownTitles.insert(TitleKey(song));
    if (song.artistId) taste.artists[song.artistId] += weight;
    if (!song.genre.empty()) taste.genres[song.genre] += weight;
  };
  for (const Song& song : liked) count(song, weight::kLiked);
  for (const Song& song : playlists) count(song, weight::kPlaylist);
  for (size_t i = 0; i < recent.size(); ++i)
    count(recent[i], weight::kRecent * (signals.autoplayOnly.contains(recent[i].id) ? weight::kAutoplay : 1) * std::pow(weight::kRecency, (double)i));
  for (const auto& [artist, completions] : signals.completionsByArtist) if (artist) taste.artists[artist] += weight::kCompletion * completions;
  for (const auto& [artist, skips] : signals.skipsByArtist) if (artist) taste.artists[artist] -= weight::kSkip * skips;
  return taste;
}

std::vector<int64_t> TopArtists(const Taste& taste, size_t limit) { return Strongest(taste.artists, limit, true); }
std::vector<std::string> TopGenres(const Taste& taste, size_t limit) { return Strongest(taste.genres, limit, false); }

std::vector<Song> Rank(const std::vector<Candidate>& candidates, const Taste& taste, size_t limit) {
  const double maxArtist = Largest(taste.artists), maxGenre = Largest(taste.genres);
  // One entry per song (the best-scoring source wins), never anything already in the library.
  struct Scored { const Song* song; double score; int64_t artist; };
  std::map<int64_t, Scored> best;
  for (const Candidate& candidate : candidates) {
    const Song& song = candidate.song;
    const int64_t artistId = candidate.artist.value_or(song.artistId);
    if (!song.id || taste.known.contains(song.id)) continue;
    double score = Popularity(candidate);
    if (!taste.Empty()) {
      const double artist = maxArtist > 0 ? At(taste.artists, artistId) / maxArtist : 0, genre = maxGenre > 0 ? At(taste.genres, song.genre) / maxGenre : 0;
      score = 0.5 * artist + 0.3 * genre + 0.2 * score;
    }
    const auto existing = best.find(song.id);
    if (existing == best.end() || existing->second.score < score) best[song.id] = {&song, score, artistId};
  }
  std::vector<Scored> remaining;
  for (const auto& [id, item] : best) remaining.push_back(item);
  std::stable_sort(remaining.begin(), remaining.end(), [](const Scored& a, const Scored& b) { return a.score > b.score; });
  // Clean and explicit editions of one recording count once.
  std::set<std::string> titles = taste.knownTitles;
  std::erase_if(remaining, [&](const Scored& s) { return !titles.insert(TitleKey(*s.song)).second; });

  std::vector<Song> picked;
  std::map<int64_t, int> perArtist;
  while (picked.size() < limit && !remaining.empty()) {
    const auto choose = [&](bool unfamiliar) {
      int choice = -1;
      double choiceScore = -INFINITY;
      for (size_t i = 0; i < remaining.size(); ++i) {
        const Scored& item = remaining[i];
        const int count = At(perArtist, item.artist);
        if (count >= kPerArtist || (unfamiliar && taste.artists.contains(item.artist))) continue;
        // A second song by the same artist has to be clearly better to come next.
        const double adjusted = item.score * std::pow(0.55, (double)count);
        if (adjusted > choiceScore) { choice = (int)i; choiceScore = adjusted; }
      }
      return choice;
    };
    const bool wantsDiscovery = !taste.Empty() && (picked.size() + 1) % kDiscoveryEvery == 0;
    int choice = choose(wantsDiscovery);
    if (choice < 0 && wantsDiscovery) choice = choose(false); // no unfamiliar artist left: fill the slot normally
    if (choice < 0) break;
    const Scored item = remaining[choice];
    remaining.erase(remaining.begin() + choice);
    picked.push_back(*item.song);
    ++perArtist[item.artist];
  }
  return picked;
}

// --- Autoplay ---------------------------------------------------------------------------------------

std::map<int64_t, double> ArtistNeighbors(const std::set<int64_t>& seeds, const std::vector<std::vector<int64_t>>& baskets) {
  std::map<int64_t, double> scores;
  for (const auto& basket : baskets) {
    std::set<int64_t> unique(basket.begin(), basket.end());
    unique.erase(0);
    const size_t hits = std::count_if(unique.begin(), unique.end(), [&](int64_t id) { return seeds.contains(id); });
    if (!hits || unique.size() <= hits) continue;
    for (const int64_t artist : unique) if (!seeds.contains(artist)) scores[artist] += (double)hits / unique.size();
  }
  const double top = Largest(scores);
  if (top <= 0) return {};
  for (auto& [artist, score] : scores) score /= top;
  return scores;
}

std::vector<Song> Continue(const Continuation& input, size_t limit) {
  namespace w = continuation;
  std::set<int64_t> seedArtists, seedIds, familiarIds;
  std::map<std::string, double> genreShare;
  for (const Song& seed : input.seeds) {
    if (seed.artistId) seedArtists.insert(seed.artistId);
    seedIds.insert(seed.id);
    if (!seed.genre.empty()) genreShare[seed.genre] += 1;
  }
  for (auto& [genre, share] : genreShare) share /= std::max<size_t>(1, input.seeds.size());
  for (const Song& song : input.familiar) familiarIds.insert(song.id);
  const double maxArtist = Largest(input.taste.artists);

  struct Scored { const Song* song; double score; bool familiar, discovery; };
  std::map<int64_t, Scored> best;
  const auto consider = [&](const Song& song, double popularity) {
    const int skips = At(input.signals.skipsBySong, song.id);
    if (!song.id || seedIds.contains(song.id) || input.exclude.contains(song.id) || input.hiddenSongs.contains(song.id) ||
        input.hiddenArtists.contains(song.artistId) || skips >= 2) return;
    const bool sameArtist = seedArtists.contains(song.artistId);
    const double similarity = sameArtist ? 1 : 0.8 * At(input.neighbors, song.artistId), genre = At(genreShare, song.genre);
    // Only songs that relate to what was playing; anything else would be a non sequitur.
    if (similarity <= 0 && genre <= 0) return;
    const double liking = At(input.taste.artists, song.artistId), affinity = maxArtist > 0 ? std::max(0.0, liking) / maxArtist : 0;
    const double penalty = w::kSongSkip * std::min(1, skips) + w::kArtistSkip * std::min(3, At(input.signals.skipsByArtist, song.artistId));
    const double score = w::kSimilarity * similarity + w::kGenre * genre + w::kTaste * affinity + w::kPopularity * popularity - penalty;
    const auto existing = best.find(song.id);
    if (existing == best.end() || existing->second.score < score) best[song.id] = {&song, score, familiarIds.contains(song.id), !sameArtist && liking <= 0};
  };
  for (const Candidate& candidate : input.candidates) consider(candidate.song, Popularity(candidate));
  for (const Song& song : input.familiar) consider(song, 0.5);

  std::vector<Scored> remaining;
  for (const auto& [id, item] : best) remaining.push_back(item);
  std::stable_sort(remaining.begin(), remaining.end(), [](const Scored& a, const Scored& b) { return a.score > b.score; });
  std::set<std::string> titles;
  for (const Song& seed : input.seeds) titles.insert(TitleKey(seed));
  std::erase_if(remaining, [&](const Scored& s) { return !titles.insert(TitleKey(*s.song)).second; });

  std::vector<Song> picked;
  std::map<int64_t, int> perArtist;
  int64_t lastArtist = input.lastArtist;
  while (picked.size() < limit) {
    const auto first = [&](auto wanted) {
      return std::find_if(remaining.begin(), remaining.end(), [&](const Scored& item) {
        const int64_t artist = item.song->artistId;
        return wanted(item) && (!artist || artist != lastArtist) && At(perArtist, artist) < w::kPerArtist;
      });
    };
    // In every three: the closest match, an artist new to the listener, a song they know.
    auto choice = remaining.end();
    if (picked.size() % 3 == 1) choice = first([](const Scored& s) { return s.discovery; });
    if (picked.size() % 3 == 2) choice = first([](const Scored& s) { return s.familiar; });
    if (choice == remaining.end()) choice = first([](const Scored&) { return true; });
    if (choice == remaining.end()) break;
    picked.push_back(*choice->song);
    remaining.erase(choice);
    lastArtist = picked.back().artistId;
    ++perArtist[lastArtist];
  }
  return picked;
}

std::vector<Song> Fallback(std::vector<Song> liked, const std::vector<Song>& chart, const std::set<int64_t>& exclude, const std::set<int64_t>& hiddenSongs,
                           const std::set<int64_t>& hiddenArtists, int64_t lastArtist, size_t limit, const std::function<void(std::vector<Song>&)>& shuffle) {
  if (shuffle) shuffle(liked);
  else std::shuffle(liked.begin(), liked.end(), std::mt19937(std::random_device{}()));
  liked.insert(liked.end(), chart.begin(), chart.end());
  std::set<int64_t> ids;
  std::set<std::string> titles;
  std::vector<Song> remaining;
  for (Song& song : liked) {
    if (!song.id || exclude.contains(song.id) || hiddenSongs.contains(song.id) || hiddenArtists.contains(song.artistId)) continue;
    if (ids.insert(song.id).second && titles.insert(TitleKey(song)).second) remaining.push_back(std::move(song));
  }
  std::vector<Song> picked;
  while (picked.size() < limit && !remaining.empty()) {
    auto next = std::find_if(remaining.begin(), remaining.end(), [&](const Song& s) { return !s.artistId || s.artistId != lastArtist; });
    if (next == remaining.end()) next = remaining.begin();
    picked.push_back(std::move(*next));
    remaining.erase(next);
    lastArtist = picked.back().artistId;
  }
  return picked;
}

} // namespace som::recommender
