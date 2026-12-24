#include "catalog.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <functional>
#include <memory>
#include <unordered_map>
#include <utility>
#include "json.h"
#include "net.h"
#include "util.h"

namespace som::catalog {
namespace {

const std::string kItunes = "https://itunes.apple.com";

std::string g_country = "us";
std::string g_countryName = "the United States";
SearchPage g_search;
int g_searchGeneration = 0;
std::unordered_map<int64_t, AlbumPage> g_albums;
std::unordered_map<int64_t, ArtistPage> g_artists;
std::unordered_map<int64_t, LyricsPage> g_lyrics;
Charts g_top;

std::string Store() { return "&country=" + g_country; }

// GET a JSON document. `done` runs on the UI thread with the parsed root.
void Fetch(const std::string& url, std::function<void(const json::Value&, bool)> done) {
  net::Get(url, [done = std::move(done)](net::Response& r) {
    bool ok = r.status == 200;
    json::Value root;
    if (ok) root = json::Value::Parse(r.body, &ok);
    done(root, ok);
  }, {}, true);
}

std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

std::string Trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t");
  if (a == std::string::npos) return {};
  return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

bool ParseAlbum(const json::Value& v, Album& a) {
  a.id = v["collectionId"].Int();
  a.title = v["collectionName"].Str();
  a.artist = v["artistName"].Str();
  a.artistId = v["artistId"].Int();
  a.artwork = v["artworkUrl100"].Str();
  a.genre = v["primaryGenreName"].Str();
  a.releaseDate = v["releaseDate"].Str();
  a.copyright = v["copyright"].Str();
  a.viewUrl = v["collectionViewUrl"].Str();
  a.trackCount = (int)v["trackCount"].Int();
  a.explicit_ = v["collectionExplicitness"].Str() == "explicit";
  return a.id != 0 && !a.title.empty();
}

std::vector<Song> Songs(const json::Value& results) {
  std::vector<Song> out;
  for (const json::Value& item : results.Items()) {
    Song s;
    if (ParseSong(item, s)) out.push_back(std::move(s));
  }
  return out;
}

// iTunes often lists an album twice (explicit and clean). Keep one of each, explicit first,
// newest first.
std::vector<Album> Tidy(std::vector<Album> albums) {
  std::stable_partition(albums.begin(), albums.end(), [](const Album& a) { return a.explicit_; });
  std::vector<Album> out;
  for (Album& a : albums) {
    const std::string key = Lower(a.title) + "|" + std::to_string(a.artistId);
    if (std::none_of(out.begin(), out.end(), [&](const Album& o) { return Lower(o.title) + "|" + std::to_string(o.artistId) == key; }))
      out.push_back(std::move(a));
  }
  std::stable_sort(out.begin(), out.end(), [](const Album& a, const Album& b) { return a.releaseDate > b.releaseDate; });
  return out;
}

void LoadTopSongs() {
  g_top.songsState = Load::Loading;
  Fetch("https://rss.applemarketingtools.com/api/v2/" + g_country + "/music/most-played/25/songs.json", [](const json::Value& root, bool ok) {
    std::vector<int64_t> order;
    std::string ids;
    if (ok) {
      for (const json::Value& item : root["feed"]["results"].Items()) {
        const int64_t id = item["id"].Int();
        if (!id) continue;
        order.push_back(id);
        if (!ids.empty()) ids += ',';
        ids += std::to_string(id);
      }
    }
    if (order.empty()) { g_top.songsState = Load::Failed; return; }
    // The chart has names only; a lookup brings album, length and track details.
    Fetch(kItunes + "/lookup?id=" + ids + Store(), [order](const json::Value& r, bool ok2) {
      if (!ok2) { g_top.songsState = Load::Failed; return; }
      std::vector<Song> found = Songs(r["results"]);
      std::vector<Song> ranked;
      for (int64_t id : order)
        for (Song& s : found)
          if (s.id == id) { ranked.push_back(s); break; }
      g_top.songs = std::move(ranked);
      g_top.songsState = g_top.songs.empty() ? Load::Failed : Load::Ready;
    });
  });
}

void LoadTopAlbums() {
  g_top.albumsState = Load::Loading;
  Fetch("https://rss.applemarketingtools.com/api/v2/" + g_country + "/music/most-played/20/albums.json", [](const json::Value& root, bool ok) {
    std::vector<Album> albums;
    if (ok) {
      for (const json::Value& item : root["feed"]["results"].Items()) {
        Album a;
        a.id = item["id"].Int();
        a.title = item["name"].Str();
        a.artist = item["artistName"].Str();
        a.artistId = item["artistId"].Int();
        a.artwork = item["artworkUrl100"].Str();
        a.releaseDate = item["releaseDate"].Str();
        a.viewUrl = item["url"].Str();
        const auto& genres = item["genres"].Items();
        if (!genres.empty()) a.genre = genres.front()["name"].Str();
        a.explicit_ = item["contentAdvisoryRating"].Str().rfind("Expl", 0) == 0;
        if (a.id && !a.title.empty()) albums.push_back(std::move(a));
      }
    }
    g_top.albums = std::move(albums);
    g_top.albumsState = g_top.albums.empty() ? Load::Failed : Load::Ready;
  });
}

bool HasLyrics(const json::Value& entry) {
  return !entry["syncedLyrics"].Str().empty() || !entry["plainLyrics"].Str().empty() || entry["instrumental"].Bool();
}

void ShowLyrics(int64_t songId, const json::Value& entry) {
  LyricsPage& page = g_lyrics[songId];
  page.text = entry["plainLyrics"].Str();
  page.lines = ParseSyncedLyrics(entry["syncedLyrics"].Str());
  page.instrumental = entry["instrumental"].Bool();
  page.state = Load::Ready;
}

// Finding a song LRCLIB's exact lookup missed. iTunes titles carry decoration LRCLIB's usually lack
// ("(feat. ...)", "[Remix]", "- Single") and album names rarely agree, so search instead.
struct LyricsSearch {
  int64_t songId = 0;
  double seconds = 0;
  std::vector<std::pair<std::string, std::string>> attempts; // title and artist, best first
  size_t next = 0;
  bool failed = false; // LRCLIB answered with an error rather than "not found": offer a retry
};

void SearchLyrics(const std::shared_ptr<LyricsSearch>& search) {
  if (search->next >= search->attempts.size()) {
    g_lyrics[search->songId].state = search->failed ? Load::Failed : Load::Ready; // Ready and empty: no lyrics
    return;
  }
  const auto& [title, artist] = search->attempts[search->next++];
  net::Get("https://lrclib.net/api/search?track_name=" + net::UrlEncode(title) + "&artist_name=" + net::UrlEncode(artist),
           [search](net::Response& r) {
    if (r.status == 0) { g_lyrics[search->songId].state = Load::Failed; return; }
    if (r.status != 200) search->failed = true;
    const json::Value results = r.status == 200 ? json::Value::Parse(r.body) : json::Value();
    if (const int hit = PickLyrics(results, search->seconds); hit >= 0) ShowLyrics(search->songId, results.Items()[hit]);
    else SearchLyrics(search);
  }, {}, true);
}

} // namespace

void Init() {
  wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
  if (!GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH)) return;
  const std::wstring name(locale);
  const size_t dash = name.find_last_of(L'-');
  if (dash != std::wstring::npos && name.size() - dash - 1 == 2) g_country = Lower(Narrow(name.substr(dash + 1)));
  wchar_t country[128] = {};
  if (GetLocaleInfoEx(locale, LOCALE_SENGLISHCOUNTRYNAME, country, (int)std::size(country))) {
    g_countryName = Narrow(country);
    if (g_countryName.rfind("United ", 0) == 0) g_countryName = "the " + g_countryName;
  }
}

const std::string& CountryName() { return g_countryName; }

void Search(const std::string& raw) {
  const std::string q = Trim(raw);
  if (q == g_search.query && g_search.state != Load::Failed) return;
  g_search = SearchPage{};
  g_search.query = q;
  const int generation = ++g_searchGeneration;
  if (q.size() < 2) return;
  g_search.state = Load::Loading;

  // Three requests; the page is ready when all have answered and at least one succeeded.
  auto pending = std::make_shared<int>(3);
  auto anyOk = std::make_shared<bool>(false);
  auto settle = [generation, pending, anyOk](bool ok) {
    *anyOk = *anyOk || ok;
    if (--*pending == 0 && generation == g_searchGeneration) g_search.state = *anyOk ? Load::Ready : Load::Failed;
  };
  const std::string term = "&term=" + net::UrlEncode(q) + Store();

  Fetch(kItunes + "/search?media=music&entity=song&limit=25" + term, [generation, settle](const json::Value& root, bool ok) {
    if (generation == g_searchGeneration && ok) g_search.songs = Songs(root["results"]);
    settle(ok);
  });
  Fetch(kItunes + "/search?media=music&entity=album&limit=24" + term, [generation, settle](const json::Value& root, bool ok) {
    if (generation == g_searchGeneration && ok) {
      std::vector<Album> albums;
      for (const json::Value& item : root["results"].Items()) {
        Album a;
        if (ParseAlbum(item, a)) albums.push_back(std::move(a));
      }
      // Keep relevance order; only drop the duplicate editions.
      std::vector<Album> unique;
      for (Album& a : albums) {
        const std::string key = Lower(a.title) + "|" + std::to_string(a.artistId);
        if (std::none_of(unique.begin(), unique.end(), [&](const Album& o) { return Lower(o.title) + "|" + std::to_string(o.artistId) == key; }))
          unique.push_back(std::move(a));
      }
      g_search.albums = std::move(unique);
    }
    settle(ok);
  });
  Fetch(kItunes + "/search?media=music&entity=musicArtist&limit=8" + term, [generation, settle](const json::Value& root, bool ok) {
    if (generation == g_searchGeneration && ok) {
      for (const json::Value& item : root["results"].Items()) {
        ArtistRef a{item["artistId"].Int(), item["artistName"].Str(), item["primaryGenreName"].Str()};
        if (a.id && !a.name.empty()) g_search.artists.push_back(std::move(a));
      }
    }
    settle(ok);
  });
}

void RetrySearch() {
  const std::string q = g_search.query;
  g_search.query.clear();
  Search(q);
}

const SearchPage& GetSearch() { return g_search; }

const AlbumPage& GetAlbum(int64_t id) {
  AlbumPage& page = g_albums[id];
  if (page.state == Load::Idle) {
    page.state = Load::Loading;
    Fetch(kItunes + "/lookup?entity=song&limit=200&id=" + std::to_string(id) + Store(), [id](const json::Value& root, bool ok) {
      AlbumPage& p = g_albums[id];
      if (ok) {
        for (const json::Value& item : root["results"].Items()) {
          if (item["wrapperType"].Str() == "collection") ParseAlbum(item, p.album);
          else {
            Song s;
            if (ParseSong(item, s)) p.songs.push_back(std::move(s));
          }
        }
        std::stable_sort(p.songs.begin(), p.songs.end(), [](const Song& a, const Song& b) {
          return a.discNumber != b.discNumber ? a.discNumber < b.discNumber : a.trackNumber < b.trackNumber;
        });
      }
      p.state = ok && p.album.id ? Load::Ready : Load::Failed;
    });
  }
  return page;
}

void RetryAlbum(int64_t id) { g_albums.erase(id); }

const ArtistPage& GetArtist(int64_t id) {
  ArtistPage& page = g_artists[id];
  if (page.state == Load::Idle) {
    page.state = Load::Loading;
    page.artist.id = id;
    Fetch(kItunes + "/lookup?entity=album&limit=100&id=" + std::to_string(id) + Store(), [id](const json::Value& root, bool ok) {
      ArtistPage& p = g_artists[id];
      if (ok) {
        std::vector<Album> albums;
        for (const json::Value& item : root["results"].Items()) {
          if (item["wrapperType"].Str() == "artist") {
            p.artist.name = item["artistName"].Str();
            p.artist.genre = item["primaryGenreName"].Str();
            p.viewUrl = item["artistLinkUrl"].Str();
          } else {
            Album a;
            if (ParseAlbum(item, a)) albums.push_back(std::move(a));
          }
        }
        p.albums = Tidy(std::move(albums));
      }
      p.state = ok && !p.artist.name.empty() ? Load::Ready : Load::Failed;
    });
    Fetch(kItunes + "/lookup?entity=song&limit=10&id=" + std::to_string(id) + Store(), [id](const json::Value& root, bool ok) {
      if (ok) g_artists[id].songs = Songs(root["results"]);
    });
  }
  return page;
}

void RetryArtist(int64_t id) { g_artists.erase(id); }

std::vector<LyricLine> ParseSyncedLyrics(const std::string& lrc) {
  std::vector<LyricLine> lines;
  double offset = 0;
  for (size_t start = 0; start < lrc.size();) {
    const size_t end = lrc.find('\n', start);
    std::string row = lrc.substr(start, end == std::string::npos ? end : end - start);
    if (!row.empty() && row.back() == '\r') row.pop_back();
    if (row.rfind("[offset:", 0) == 0 && row.back() == ']') {
      int ms = 0;
      const char* begin = row.data() + 8;
      if (*begin == '+') ++begin;
      const auto result = std::from_chars(begin, row.data() + row.size() - 1, ms);
      if (result.ec == std::errc{} && result.ptr == row.data() + row.size() - 1) offset = ms / 1000.0;
    }
    std::vector<double> times;
    size_t pos = 0;
    while (pos < row.size() && row[pos] == '[') {
      const size_t close = row.find(']', pos), colon = row.find(':', pos);
      if (close == std::string::npos || colon == std::string::npos || colon >= close) break;
      int minutes = 0;
      double seconds = 0;
      const auto m = std::from_chars(row.data() + pos + 1, row.data() + colon, minutes);
      const auto s = std::from_chars(row.data() + colon + 1, row.data() + close, seconds);
      if (m.ec != std::errc{} || m.ptr != row.data() + colon || minutes < 0 ||
          s.ec != std::errc{} || s.ptr != row.data() + close || !std::isfinite(seconds) || seconds < 0 || seconds >= 60) break;
      times.push_back(minutes * 60.0 + seconds);
      pos = close + 1;
    }
    for (double time : times) lines.push_back({time, Trim(row.substr(pos))});
    if (end == std::string::npos) break;
    start = end + 1;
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

int ActiveLyricLine(const std::vector<LyricLine>& lines, double seconds) {
  if (!std::isfinite(seconds)) return -1;
  const auto next = std::upper_bound(lines.begin(), lines.end(), seconds,
      [](double time, const LyricLine& line) { return time < line.time; });
  return next == lines.begin() ? -1 : (int)(next - lines.begin()) - 1;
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
  out = Trim(out);
  return out.empty() ? title : out;
}

std::string LeadArtist(const std::string& artist) {
  std::string out = artist;
  for (const char* separator : {" & ", ", ", " feat.", " feat ", " featuring ", " x ", " with "})
    if (const size_t at = Lower(out).find(separator); at != std::string::npos) out.erase(at);
  out = Trim(out);
  return out.empty() ? artist : out;
}

int PickLyrics(const json::Value& results, double seconds) {
  constexpr double kTolerance = 6;
  int best = -1, usable = 0, last = -1;
  std::pair<int, double> bestRank;
  const auto& items = results.Items();
  for (int i = 0; i < (int)items.size(); ++i) {
    if (!HasLyrics(items[i])) continue;
    ++usable;
    last = i;
    const double gap = seconds > 0 ? std::fabs(items[i]["duration"].Num(HUGE_VAL) - seconds) : 0;
    if (gap > kTolerance) continue;
    const std::pair<int, double> rank{items[i]["syncedLyrics"].Str().empty() ? 1 : 0, gap};
    if (best < 0 || rank < bestRank) { best = i; bestRank = rank; }
  }
  return best >= 0 ? best : usable == 1 ? last : -1;
}

const LyricsPage& GetLyrics(const Song& song) {
  LyricsPage& page = g_lyrics[song.id];
  if (page.state != Load::Idle) return page;
  page.state = Load::Loading;
  auto search = std::make_shared<LyricsSearch>();
  search->songId = song.id;
  search->seconds = song.durationMs / 1000.0;
  search->attempts = {{CleanTitle(song.title), LeadArtist(song.artist)}};
  if (search->attempts[0] != std::pair(song.title, song.artist)) search->attempts.push_back({song.title, song.artist});

  std::string url = "https://lrclib.net/api/get?track_name=" + net::UrlEncode(song.title)
      + "&artist_name=" + net::UrlEncode(song.artist)
      + "&album_name=" + net::UrlEncode(song.album);
  if (song.durationMs > 0) url += "&duration=" + std::to_string(song.durationMs / 1000);
  net::Get(url, [search](net::Response& r) {
    bool ok = false;
    const json::Value root = json::Value::Parse(r.body, &ok);
    if (r.status == 0 || (r.status == 200 && (!ok || root.type() != json::Value::Type::Object))) {
      g_lyrics[search->songId].state = Load::Failed;
    } else if (r.status == 200 && HasLyrics(root)) {
      ShowLyrics(search->songId, root);
    } else {
      search->failed = r.status != 200 && r.status != 404;
      SearchLyrics(search);
    }
  }, {}, true);
  return page;
}

void RetryLyrics(int64_t id) {
  const auto it = g_lyrics.find(id);
  if (it != g_lyrics.end() && it->second.state != Load::Loading) g_lyrics.erase(it);
}

const Charts& GetTop() {
  if (g_top.songsState == Load::Idle) LoadTopSongs();
  if (g_top.albumsState == Load::Idle) LoadTopAlbums();
  return g_top;
}

void RetryTop() {
  if (g_top.songsState == Load::Failed) g_top.songsState = Load::Idle;
  if (g_top.albumsState == Load::Failed) g_top.albumsState = Load::Idle;
}

bool ParseSong(const json::Value& v, Song& s) {
  const std::string kind = v["kind"].Str();
  if (!kind.empty() && kind != "song") return false; // music videos, podcasts and such
  s.id = v["trackId"].Int();
  s.title = v["trackName"].Str();
  s.artist = v["artistName"].Str();
  s.album = v["collectionName"].Str();
  s.artistId = v["artistId"].Int();
  s.albumId = v["collectionId"].Int();
  s.trackNumber = (int)v["trackNumber"].Int();
  s.discNumber = std::max(1, (int)v["discNumber"].Int(1));
  s.discCount = std::max(1, (int)v["discCount"].Int(1));
  s.durationMs = (int)v["trackTimeMillis"].Int();
  s.artwork = v["artworkUrl100"].Str();
  s.genre = v["primaryGenreName"].Str();
  s.releaseDate = v["releaseDate"].Str();
  s.viewUrl = v["trackViewUrl"].Str();
  s.explicit_ = v["trackExplicitness"].Str() == "explicit";
  return s.id != 0 && !s.title.empty();
}

std::string SongJson(const Song& s) {
  std::string o = "{\"wrapperType\":\"track\",\"kind\":\"song\"";
  auto num = [&o](const char* key, int64_t v) { o += ",\""; o += key; o += "\":"; o += std::to_string(v); };
  auto str = [&o](const char* key, const std::string& v) {
    if (v.empty()) return;
    o += ",\""; o += key; o += "\":"; o += json::Quote(v);
  };
  num("trackId", s.id);
  str("trackName", s.title);
  str("artistName", s.artist);
  num("artistId", s.artistId);
  str("collectionName", s.album);
  num("collectionId", s.albumId);
  num("trackNumber", s.trackNumber);
  num("discNumber", s.discNumber);
  num("discCount", s.discCount);
  num("trackTimeMillis", s.durationMs);
  str("artworkUrl100", s.artwork);
  str("primaryGenreName", s.genre);
  str("releaseDate", s.releaseDate);
  str("trackViewUrl", s.viewUrl);
  if (s.explicit_) o += ",\"trackExplicitness\":\"explicit\"";
  return o + "}";
}

} // namespace som::catalog
