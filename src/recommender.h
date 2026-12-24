#pragma once
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "listening_log.h"
#include "model.h"

// som's recommendations: a small ranking worked out on this PC from what the listener likes, keeps in
// playlists and has played lately. Nothing about their taste leaves the PC; the candidates come from public
// catalog lookups (their artists' top songs and genre charts) and their own music server.
//
// It is deliberately simple and explainable: affinity for the artist, affinity for the genre and chart
// popularity, then a pass that spreads artists out and keeps some discovery in the list.
namespace som::recommender {

// What the listening log says, boiled down for ranking.
struct Signals {
  std::map<int64_t, int> skipsBySong, skipsByArtist;
  std::map<int64_t, int> completionsByArtist; // songs the listener chose and heard out
  std::set<int64_t> autoplayOnly;             // songs only ever heard because autoplay picked them
  // The artists in each listening session, from songs the listener chose and didn't skip.
  std::vector<std::vector<int64_t>> sessionArtists;
  bool operator==(const Signals&) const = default;
};
Signals SignalsFrom(const std::vector<ListenEvent>& events);

struct Taste {
  std::map<int64_t, double> artists;
  std::map<std::string, double> genres;
  // Songs already in the library, which "For you" never repeats.
  std::set<int64_t> known;
  std::set<std::string> knownTitles;
  bool Empty() const { return artists.empty() && genres.empty(); }
};

struct Candidate {
  enum class Source { Artist, Genre, Chart };
  Song song;
  Source source = Source::Chart;
  int rank = 0; // 0 for the first entry of the list it came from
  int listLength = 0;
  // The artist the listener's taste knows this song's artist by, when that isn't the song's own artist
  // ID: a song from the music server by an artist liked from the catalog.
  std::optional<int64_t> artist;
};
// A whole list from one place, in its order.
void AddCandidates(std::vector<Candidate>& to, const std::vector<Song>& list, Candidate::Source source, std::optional<int64_t> artist = {});

// How much one song says about the listener's taste.
namespace weight {
inline constexpr double kLiked = 3, kPlaylist = 2, kRecent = 1;
inline constexpr double kRecency = 0.93;   // each older recent play counts a little less than the one after it
// A recent play autoplay chose counts this much of one the listener chose, so the recommendations don't
// drift toward their own guesses.
inline constexpr double kAutoplay = 0.25;
inline constexpr double kCompletion = 0.4; // each song the listener chose and heard out adds this to its artist
inline constexpr double kSkip = 0.6;       // each quick skip takes this from the song's artist
} // namespace weight

Taste TasteOf(const std::vector<Song>& liked, const std::vector<Song>& recent, const std::vector<Song>& playlists, const Signals& signals = {});
std::vector<int64_t> TopArtists(const Taste& taste, size_t limit); // to fetch top songs for, strongest first
std::vector<std::string> TopGenres(const Taste& taste, size_t limit);

inline constexpr int kPerArtist = 2;      // at most this many songs by one artist
inline constexpr int kDiscoveryEvery = 3; // every third pick goes to an artist the listener hasn't played, if any
std::vector<Song> Rank(const std::vector<Candidate>& candidates, const Taste& taste, size_t limit);

// "Song (feat. X) [Remastered]" by "Artist & Friend" and its clean edition share a key.
std::string TitleKey(const Song& song);

// --- Autoplay's ranking: what should play after the songs the listener chose, so the music doesn't stop
// when an album, playlist or queue ends.
//
// It starts from seeds (songs from what is playing) and scores candidates by how close they sit to them:
// the same artist, artists the listener keeps alongside them in playlists and listening sessions, the
// seeds' genres, their long-term taste and chart popularity, minus what they keep skipping. Then it shapes
// the batch: never the same artist twice in a row, a familiar song and a discovery in every three, and
// nothing recently played, already queued or marked "Not interested".

// Item-to-item similarity between artists, from what the listener keeps together. Each playlist and each
// listening session is a basket; an artist scores for every basket it shares with a seed artist, and a
// basket of a few artists says more than one of hundreds. Scaled so the closest artist is 1. The seeds
// themselves aren't included.
std::map<int64_t, double> ArtistNeighbors(const std::set<int64_t>& seeds, const std::vector<std::vector<int64_t>>& baskets);

struct Continuation {
  std::vector<Song> seeds;
  std::vector<Candidate> candidates; // the seed and neighbour artists' popular songs, the seeds' genre charts
  std::vector<Song> familiar;        // songs the listener already has (liked and in playlists)
  Taste taste;
  Signals signals;
  std::map<int64_t, double> neighbors; // from ArtistNeighbors
  std::set<int64_t> exclude;           // recently played or already queued: never picked
  std::set<int64_t> hiddenSongs, hiddenArtists;
  int64_t lastArtist = 0; // the artist of the song that will play just before these
};

namespace continuation {
inline constexpr double kSimilarity = 0.4, kGenre = 0.25, kTaste = 0.15, kPopularity = 0.2;
// For a song skipped before, and for each skip of its artist (up to three).
inline constexpr double kSongSkip = 0.5, kArtistSkip = 0.1;
inline constexpr int kPerArtist = 2; // at most this many songs by one artist in a batch
} // namespace continuation

std::vector<Song> Continue(const Continuation& input, size_t limit);

// When recommending fails or times out: the listener's liked songs shuffled, topped up with the chart, so
// playback never dead-ends. Same exclusions, and artists spread out.
std::vector<Song> Fallback(std::vector<Song> liked, const std::vector<Song>& chart, const std::set<int64_t>& exclude, const std::set<int64_t>& hiddenSongs,
                           const std::set<int64_t>& hiddenArtists, int64_t lastArtist, size_t limit, const std::function<void(std::vector<Song>&)>& shuffle = {});

} // namespace som::recommender
