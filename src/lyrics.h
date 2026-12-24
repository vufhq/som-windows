#pragma once
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "async.h"
#include "model.h"
#include "net.h"

namespace som {

struct LyricLine {
  double time = 0;
  std::string text;
  bool operator==(const LyricLine&) const = default;
};

// How one line of the full player's large synced lyrics is drawn.
struct LyricEmphasis {
  double opacity = 1, blur = 0;
  bool operator==(const LyricEmphasis&) const = default;
};

struct LyricsCandidate {
  std::optional<double> duration;
  std::string plain, synced;
  bool instrumental = false;
  bool HasLyrics() const { return !synced.empty() || !plain.empty() || instrumental; }
};

namespace lyrics {

// LRC, with repeated timestamps, an optional offset in milliseconds, and lines sung at once.
std::vector<LyricLine> Parse(const std::string& lrc);
// The last line begun by then; -1 before the first.
int ActiveIndex(const std::vector<LyricLine>& lines, double seconds);

// "Deuces (Remix) [feat. Kanye West]" -> "Deuces"; "Song - Single" -> "Song".
std::string CleanTitle(const std::string& title);
// The lead artist of "A & B", "A, B" or "A feat. B".
std::string LeadArtist(const std::string& artist);

LyricsCandidate ParseCandidate(const json::Value& v);
// The best candidate for a song this long: synced beats plain, then the closest length. When nothing
// is within `tolerance` seconds, only a lone result counts. -1 when none will do.
int Pick(const std::vector<LyricsCandidate>& candidates, double seconds, double tolerance = 6);

// How many lines either side of the current one are blurred; lines further out are only faded.
inline constexpr int kBlurReach = 3;
inline constexpr LyricEmphasis kDistant{0.15, 0};
// While the lyrics play along (`focused`: a song is playing, a line is current and the listener isn't
// scrolling) lines fade and blur with distance. Otherwise all are sharp, at `reading`; the current
// line, if there is one, stays brightest. `active` is -1 when no line is current.
LyricEmphasis Emphasis(int index, int active, bool focused, double reading);

} // namespace lyrics

// Lyrics from LRCLIB, kept for the session: the exact entry when its details agree with the song's,
// otherwise the best match of a search on the cleaned title and lead artist.
class Lyrics {
public:
  struct Page {
    Load state = Load::Idle;
    std::string text;
    std::vector<LyricLine> lines;
    bool instrumental = false;
  };
  using Fetch = std::function<Task<net::Response>(std::string url, CancelToken cancel)>;

  explicit Lyrics(Fetch fetch = {});
  const Page& For(int64_t songId) const;
  Task<void> LoadFor(Song song, bool retry = false, CancelToken cancel = {});

private:
  Fetch fetch_;
  std::unordered_map<int64_t, Page> pages_;
};

} // namespace som
