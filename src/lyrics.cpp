#include "lyrics.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>
#include "json.h"
#include "text.h"

namespace som {
namespace lyrics {
namespace {

// Swift's Int(_:) and Double(_:): the whole text or nothing, with an optional sign.
bool Whole(std::string_view s, int& out) {
  if (!s.empty() && s[0] == '+') s.remove_prefix(1);
  if (s.empty() || s[0] == '+') return false;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
  return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

bool Decimal(std::string_view s, double& out) {
  if (!s.empty() && s[0] == '+') s.remove_prefix(1);
  if (s.empty() || s[0] == '+') return false;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
  return r.ec == std::errc() && r.ptr == s.data() + s.size() && std::isfinite(out);
}

} // namespace

std::vector<LyricLine> Parse(const std::string& lrc) {
  double offset = 0;
  std::vector<LyricLine> lines;
  for (size_t start = 0; start <= lrc.size();) {
    size_t end = lrc.find_first_of("\r\n", start);
    if (end == std::string::npos) end = lrc.size();
    std::string row = text::Trim(std::string_view(lrc).substr(start, end - start));
    start = end + 1;
    if (row.starts_with("[offset:") && row.ends_with("]")) {
      if (int ms = 0; Whole(std::string_view(row).substr(8, row.size() - 9), ms)) offset = ms / 1000.0;
    }
    std::vector<double> times;
    size_t at = 0;
    while (at < row.size() && row[at] == '[') {
      const size_t close = row.find(']', at);
      if (close == std::string::npos) break;
      const std::string_view stamp = std::string_view(row).substr(at + 1, close - at - 1);
      const size_t colon = stamp.find(':');
      int minutes = 0;
      double seconds = 0;
      if (colon == std::string_view::npos || stamp.find(':', colon + 1) != std::string_view::npos || !Whole(stamp.substr(0, colon), minutes) ||
          minutes < 0 || !Decimal(stamp.substr(colon + 1), seconds) || seconds < 0 || seconds >= 60) break;
      times.push_back(minutes * 60.0 + seconds);
      at = close + 1;
    }
    for (double time : times) lines.push_back({time, text::Trim(std::string_view(row).substr(at))});
  }
  for (LyricLine& line : lines) line.time = std::max(0.0, line.time - offset);
  std::stable_sort(lines.begin(), lines.end(), [](const LyricLine& a, const LyricLine& b) { return a.time < b.time; });
  std::vector<LyricLine> merged;
  for (LyricLine& line : lines) {
    if (!merged.empty() && merged.back().time == line.time) {
      if (!line.text.empty() && merged.back().text != line.text) {
        if (!merged.back().text.empty()) merged.back().text += '\n';
        merged.back().text += line.text;
      }
    } else merged.push_back(std::move(line));
  }
  return merged;
}

int ActiveIndex(const std::vector<LyricLine>& lines, double seconds) {
  if (!std::isfinite(seconds)) return -1;
  const auto next = std::upper_bound(lines.begin(), lines.end(), seconds, [](double t, const LyricLine& line) { return t < line.time; });
  return (int)(next - lines.begin()) - 1;
}

std::string CleanTitle(const std::string& title) {
  std::string out = title;
  for (const char* pair : {"()", "[]"}) {
    for (;;) {
      const size_t open = out.find(pair[0]);
      const size_t close = open == std::string::npos ? open : out.find(pair[1], open);
      if (close == std::string::npos) break;
      out.erase(open, close - open + 1);
    }
  }
  if (const size_t dash = out.find(" - "); dash != std::string::npos) out.erase(dash);
  out = text::Trim(out);
  return out.empty() ? title : out;
}

std::string LeadArtist(const std::string& artist) {
  std::string out = artist;
  for (const char* separator : {" & ", ", ", " feat.", " feat ", " featuring ", " x ", " with "})
    if (const size_t at = text::FindIgnoringCase(out, separator); at != std::string::npos) out.erase(at);
  out = text::Trim(out);
  return out.empty() ? artist : out;
}

LyricsCandidate ParseCandidate(const json::Value& v) {
  LyricsCandidate c;
  if (v["duration"].IsNumber()) c.duration = v["duration"].Num();
  c.plain = v["plainLyrics"].Str();
  c.synced = v["syncedLyrics"].Str();
  c.instrumental = v["instrumental"].Bool();
  return c;
}

int Pick(const std::vector<LyricsCandidate>& candidates, double seconds, double tolerance) {
  int best = -1, usable = 0, last = -1;
  std::pair<int, double> bestRank;
  for (int i = 0; i < (int)candidates.size(); ++i) {
    const LyricsCandidate& c = candidates[i];
    if (!c.HasLyrics()) continue;
    ++usable;
    last = i;
    const double gap = seconds > 0 ? std::fabs(c.duration.value_or(HUGE_VAL) - seconds) : 0;
    if (gap > tolerance) continue;
    const std::pair<int, double> rank{c.synced.empty() ? 1 : 0, gap};
    if (best < 0 || rank < bestRank) { best = i; bestRank = rank; }
  }
  return best >= 0 ? best : usable == 1 ? last : -1;
}

LyricEmphasis Emphasis(int index, int active, bool focused, double reading) {
  if (active >= 0 && index == active) return {1, 0};
  if (!focused || active < 0) return {reading, 0};
  const int distance = std::abs(index - active);
  if (distance > kBlurReach) return kDistant;
  return {0.55 - distance * 0.08, distance * 1.6};
}

} // namespace lyrics

Lyrics::Lyrics(Fetch fetch) : fetch_(std::move(fetch)) {
  if (!fetch_) fetch_ = [](std::string url, CancelToken cancel) { return net::Fetch(net::Client::General, {std::move(url)}, cancel); };
}

const Lyrics::Page& Lyrics::For(int64_t songId) const {
  static const Page none;
  const auto it = pages_.find(songId);
  return it == pages_.end() ? none : it->second;
}

Task<void> Lyrics::LoadFor(Song song, bool retry, CancelToken cancel) {
  const Load state = For(song.id).state;
  if (state != Load::Idle && !(retry && state == Load::Failed)) co_return;
  pages_[song.id] = {Load::Loading};
  // Someone who left before the answer came may come back and ask again.
  const auto fail = [&] { pages_[song.id] = {cancel.Cancelled() ? Load::Idle : Load::Failed}; };

  bool transient = false;
  std::optional<LyricsCandidate> found;

  // 1. The exact lookup, which is right whenever the details agree with LRCLIB's.
  std::string url = "https://lrclib.net/api/get?track_name=" + net::UrlEncode(song.title) + "&artist_name=" + net::UrlEncode(song.artist) +
                    "&album_name=" + net::UrlEncode(song.album);
  if (song.durationMs > 0) url += "&duration=" + std::to_string(song.durationMs / 1000);
  const net::Response exact = co_await fetch_(url, cancel);
  if (exact.status == 0 || cancel.Cancelled()) { fail(); co_return; }
  if (exact.status == 200) {
    bool ok = false;
    const json::Value root = json::Value::Parse(exact.body, &ok);
    if (!ok || !root.IsObject()) { fail(); co_return; }
    if (LyricsCandidate hit = lyrics::ParseCandidate(root); hit.HasLyrics()) found = std::move(hit);
  } else if (exact.status != 404) {
    transient = true;
  }

  // 2. Otherwise search on the cleaned title and lead artist, then on the title as it is.
  if (!found) {
    const std::pair<std::string, std::string> attempts[] = {{lyrics::CleanTitle(song.title), lyrics::LeadArtist(song.artist)}, {song.title, song.artist}};
    std::set<std::pair<std::string, std::string>> tried;
    for (const auto& attempt : attempts) {
      if (!tried.insert(attempt).second) continue;
      const net::Response r = co_await fetch_("https://lrclib.net/api/search?track_name=" + net::UrlEncode(attempt.first) +
                                              "&artist_name=" + net::UrlEncode(attempt.second), cancel);
      if (r.status == 0 || cancel.Cancelled()) { fail(); co_return; }
      if (r.status != 200) { transient = true; continue; }
      const json::Value list = json::Value::Parse(r.body);
      std::vector<LyricsCandidate> results;
      for (const json::Value& item : list.Items()) results.push_back(lyrics::ParseCandidate(item));
      if (const int hit = lyrics::Pick(results, song.Duration()); hit >= 0) { found = std::move(results[hit]); break; }
    }
  }

  if (found) pages_[song.id] = {Load::Ready, found->plain, lyrics::Parse(found->synced), found->instrumental};
  else if (transient) fail(); // LRCLIB answered with an error rather than "not found": offer a retry
  else pages_[song.id] = {Load::Ready};
}

} // namespace som
