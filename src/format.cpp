#include "format.h"
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include "lyrics.h"
#include "text.h"

namespace som::format {

std::string Clock(double seconds) {
  const long long s = std::isfinite(seconds) ? std::max(0ll, (long long)seconds) : 0;
  char buf[32];
  snprintf(buf, sizeof buf, "%lld:%02lld", s / 60, s % 60);
  return buf;
}

std::string Ago(double seconds) {
  const auto ago = [](long long n, const char* unit) { return std::to_string(n) + " " + unit + (n == 1 ? " ago" : "s ago"); };
  constexpr double kMinute = 60, kHour = 60 * kMinute, kDay = 24 * kHour;
  const auto of = [&](double unit) { return std::llround(seconds / unit); };
  if (!(seconds >= 0.5)) return "now";
  if (of(1) < 60) return ago(of(1), "second");
  if (of(kMinute) < 60) return ago(of(kMinute), "minute");
  if (of(kHour) < 24) return ago(of(kHour), "hour");
  if (of(kDay) < 7) return of(kDay) == 1 ? "yesterday" : ago(of(kDay), "day");
  if (of(kDay) < 30) return of(kDay * 7) == 1 ? "last week" : ago(of(kDay * 7), "week");
  if (of(kDay) < 365) return of(kDay * 30.4) <= 1 ? "last month" : ago(std::min(11ll, of(kDay * 30.4)), "month");
  return of(kDay * 365) == 1 ? "last year" : ago(of(kDay * 365), "year");
}

std::string Greeting(int hour) {
  return hour < 5 ? "Good night" : hour < 12 ? "Good morning" : hour < 17 ? "Good afternoon" : hour < 22 ? "Good evening" : "Good night";
}

std::string Greeting() {
  SYSTEMTIME now;
  GetLocalTime(&now);
  return Greeting(now.wHour);
}

std::string Year(const std::string& iso) { return iso.substr(0, 4); }

std::string LongDate(const std::string& iso) {
  static const char* const kMonths[] = {"January", "February", "March", "April", "May", "June",
                                        "July", "August", "September", "October", "November", "December"};
  if (iso.size() < 10) return Year(iso);
  int part[3] = {}, n = 0;
  const char *at = iso.data(), *end = at + 10;
  while (n < 3) {
    const auto r = std::from_chars(at, end, part[n]);
    if (r.ec != std::errc()) return Year(iso);
    ++n;
    at = r.ptr;
    if (n < 3) { if (at == end || *at != '-') return Year(iso); ++at; }
  }
  if (at != end || part[1] < 1 || part[1] > 12) return Year(iso);
  return std::string(kMonths[part[1] - 1]) + " " + std::to_string(part[2]) + ", " + std::to_string(part[0]);
}

Titled AlbumTitle(const std::string& title) {
  for (const auto& [suffix, kind] : {std::pair<std::string, const char*>{" - Single", "Single"}, {" - EP", "EP"}})
    if (title.ends_with(suffix)) return {title.substr(0, title.size() - suffix.size()), kind};
  return {title, "Album"};
}

std::string ArtistAndAlbum(const std::string& artist, const std::string& rawAlbum, const std::string& title) {
  const std::string album = AlbumTitle(rawAlbum).title;
  if (album.empty() || text::SameIgnoringAccents(lyrics::CleanTitle(album), lyrics::CleanTitle(title))) return artist;
  return artist.empty() ? album : artist + " — " + album;
}

std::string Summary(const std::vector<Song>& songs) {
  long long ms = 0;
  for (const Song& s : songs) ms += s.durationMs;
  const long long minutes = (ms + 30'000) / 60'000;
  return std::to_string(songs.size()) + (songs.size() == 1 ? " song, " : " songs, ") + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes");
}

} // namespace som::format
