#pragma once
#include <algorithm>
#include <climits>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "fake_http.h"
#include "fixtures.h"
#include "json.h"
#include "music_server.h"
#include "text.h"

// An OpenSubsonic server in memory: MusicServer is handed Respond() instead of the network. The same
// made-up address and key as the Swift tests use.
namespace fixtures {

inline const std::string kServer = "http://10.20.30.40:4533";
inline const std::string kAway = "https://music.example.com";
inline const std::string kKey = "k3y+/=&?#é spaced";
inline const std::string kEncodedKey = "k3y%2B%2F%3D%26%3F%23%C3%A9%20spaced";

inline som::MusicServer::Configuration ServerConfig(const std::string& address = kServer, const std::string& key = kKey) {
  return *som::MusicServer::Configuration::Make(address, "", key);
}
inline std::string StreamUrl(const std::string& id, const std::string& base = kServer) {
  return base + "/rest/stream?id=" + id + "&apiKey=" + kEncodedKey + "&v=1.16.1&c=som&format=raw";
}

struct Asked {
  std::string url, host, path;
  std::map<std::string, std::string> query;
  som::net::Headers headers;
  explicit Asked(const som::net::Request& r) : url(r.url), headers(r.headers) {
    const size_t start = url.find("://") + 3, slash = url.find('/', start), mark = url.find('?', start);
    host = url.substr(start, slash - start);
    if (const size_t colon = host.find(':'); colon != std::string::npos) host.erase(colon);
    path = url.substr(slash, mark - slash);
    for (size_t at = mark == std::string::npos ? url.size() : mark + 1; at < url.size();) {
      const size_t end = std::min(url.find('&', at), url.size()), equals = url.find('=', at);
      query[url.substr(at, equals - at)] = fake::Decode(url.substr(equals + 1, end - equals - 1));
      at = end + 1;
    }
  }
  bool Ends(const std::string& name) const { return path.ends_with("/" + name); }
  std::string Query(const std::string& name) const { const auto it = query.find(name); return it == query.end() ? "" : it->second; }
  std::string Header(const std::string& name) const { for (const auto& [k, v] : headers) if (k == name) return v; return ""; }
};

inline som::net::Response Answer(int status, std::string body) { som::net::Response r; r.status = status; r.body = std::move(body); return r; }
inline som::net::Response NoAnswer(som::net::Error error = som::net::Error::CannotConnect) { som::net::Response r; r.error = error; return r; }
inline som::net::Response Subsonic(const std::string& members) { return Answer(200, "{\"subsonic-response\":{" + members + "}}"); }

// Answers search3 the way Navidrome's simple matching does: every word of the query has to appear in an
// entry's title, artist or album. The empty query lists every entry, a page at a time.
class FakeServer {
public:
  std::vector<som::MusicServer::Entry> entries;
  bool isDown = false;
  std::map<std::string, som::async::Promise<void>> held; // by title: the search waits until released
  std::string lastScan = "2026-12-01T10:00:00Z";
  bool listsNothing = false, ignoresOffset = false;
  int listingLimit = INT_MAX; // pages answered before it stops answering
  std::set<std::string> unreachableHosts, deniedHosts;

  std::vector<Asked> seen, requests, checks, listings, covers; // everything; searches; keyless checks; pages; covers
  int scanChecks = 0, answered = 0;
  std::vector<std::string> Queries() const { std::vector<std::string> q; for (const auto& r : requests) q.push_back(r.Query("query")); return q; }

  void Add(const som::Song& s) {
    som::MusicServer::Entry e;
    e.id = "lib-" + std::to_string(s.id);
    e.title = s.title; e.artist = s.artist; e.album = s.album; e.duration = s.durationMs / 1000;
    entries.push_back(std::move(e));
  }

  som::Task<som::net::Response> Respond(som::net::Request request, som::CancelToken) {
    const Asked a(request);
    seen.push_back(a);
    if (unreachableHosts.contains(a.host)) co_return NoAnswer();
    if (deniedHosts.contains(a.host)) co_return NoAnswer(som::net::Error::Blocked);
    if (a.Ends("getOpenSubsonicExtensions")) {
      checks.push_back(a);
      if (isDown) co_return NoAnswer(som::net::Error::TimedOut);
      co_return Subsonic(R"("status":"ok","openSubsonicExtensions":[{"name":"apiKeyAuthentication","versions":[1]}])");
    }
    if (a.Ends("getCoverArt")) {
      covers.push_back(a);
      if (isDown) co_return NoAnswer(som::net::Error::TimedOut);
      if (a.Query("id") == "missing") co_return Subsonic(R"("status":"failed","error":{"code":70})");
      co_return Answer(200, "\x89PNG");
    }
    if (a.Ends("ping")) co_return isDown ? NoAnswer(som::net::Error::TimedOut) : Subsonic(R"("status":"ok")");
    if (a.Ends("getScanStatus")) {
      ++scanChecks;
      if (isDown) co_return NoAnswer(som::net::Error::TimedOut);
      co_return Subsonic(R"("status":"ok","scanStatus":{"scanning":false)" + (lastScan.empty() ? "" : ",\"lastScan\":\"" + lastScan + "\"") + "}");
    }
    if (a.Query("query") == "\"\"") {
      listings.push_back(a);
      if (isDown || (int)listings.size() > listingLimit) co_return NoAnswer(som::net::Error::TimedOut);
      const size_t offset = ignoresOffset ? 0 : std::stoul(a.Query("songOffset")), count = std::stoul(a.Query("songCount"));
      std::vector<const som::MusicServer::Entry*> page;
      for (size_t i = offset; !listsNothing && i < entries.size() && page.size() < count; ++i) page.push_back(&entries[i]);
      co_return Found(page);
    }
    requests.push_back(a);
    if (isDown) co_return NoAnswer(som::net::Error::TimedOut);
    std::vector<const som::MusicServer::Entry*> hits;
    const std::string query = som::text::Lower(a.Query("query"));
    for (const auto& e : entries) {
      const std::string all = som::text::Lower(e.title + " " + e.artist.value_or("") + " " + e.album.value_or(""));
      bool every = true;
      for (size_t at = 0; at < query.size();) {
        const size_t end = std::min(query.find(' ', at), query.size());
        every = every && all.find(query.substr(at, end - at)) != std::string::npos;
        at = end + 1;
      }
      if (every) hits.push_back(&e);
    }
    const som::net::Response found = Found(hits);
    std::vector<som::Task<void>> waiting;
    for (const auto* e : hits) if (held.contains(e->title)) waiting.push_back(held[e->title].GetTask());
    for (const auto& gate : waiting) co_await gate;
    ++answered;
    co_return found;
  }
  som::MusicServer::Request Fetch() { return [this](som::net::Request r, som::CancelToken c) { return Respond(std::move(r), c); }; }

private:
  static som::net::Response Found(const std::vector<const som::MusicServer::Entry*>& list) {
    som::json::Value songs = som::json::Value::Array();
    for (const auto* e : list) songs.Push(e->Json());
    return Subsonic("\"status\":\"ok\",\"searchResult3\":{\"song\":" + som::json::Write(songs) + "}");
  }
};

// The same server at home and away. Either can stop answering; every request is noted.
struct TwoAddresses {
  FakeServer server;
  bool homeUp = true, awayUp = true;
  std::vector<Asked> log;
  std::vector<Asked> At(const std::string& host) const { std::vector<Asked> out; for (const auto& a : log) if (a.host == host) out.push_back(a); return out; }
  som::MusicServer::Request Fetch() {
    return [this](som::net::Request r, som::CancelToken c) {
      const Asked a(r);
      log.push_back(a);
      if (a.host == "10.20.30.40" ? !homeUp : !awayUp) return som::Task<som::net::Response>::Of(NoAnswer());
      return server.Respond(std::move(r), c);
    };
  }
};

inline som::MusicServer::Entry MakeEntry(const std::string& id, const std::string& title, const std::string& artist = "Artist",
                                         const std::string& album = "Album 1", std::optional<int> seconds = 180) {
  som::MusicServer::Entry e;
  e.id = id; e.title = title; e.artist = artist; e.album = album; e.duration = seconds;
  return e;
}

inline som::Song CatalogSong(const std::string& title, const std::string& artist = "Artist", const std::string& album = "Album 1", int ms = 180'000) {
  som::Song s = MakeSong(99);
  s.title = title; s.artist = artist; s.album = album; s.durationMs = ms;
  return s;
}

inline som::Album CatalogAlbum(const std::string& title, const std::string& artist = "Artist", int64_t id = 1) {
  som::Album a;
  a.id = id; a.title = title; a.artist = artist;
  return a;
}

} // namespace fixtures
