#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "fake_http.h"

// A small OpenSubsonic server on this PC, with real sound, for tests and for trying som out by hand
// (som_fake_server). It answers the way Navidrome does, and misbehaves on request.
namespace fake {

struct MusicTrack {
  std::string id, title, artist, album, albumId, artistId, genre, cover;
  int year = 0, track = 0, seconds = 12;
  std::string file, type; // the sound, and what it's called: audio/flac …
};

class MusicServer {
public:
  explicit MusicServer(std::vector<MusicTrack> tracks = {}, int port = 0);
  std::string Url(const std::string& path = "") const { return http_->Url(path); }
  std::string StreamUrl(const std::string& id) const { return Url("/rest/stream?id=" + id + "&apiKey=" + key + "&v=1.16.1&c=som&format=raw"); }
  int Port() const { return http_->Port(); }
  std::vector<HttpRequest> Requests() const { return http_->Requests(); }
  std::vector<HttpRequest> Streams() const; // the requests for sound
  void Stop() { http_->Stop(); }

  std::string key = "test-key";
  std::string accessId, accessSecret; // Cloudflare Access: everything else is refused with a 403

  std::atomic<bool> ignoreRanges{false};   // always the whole file, from the start
  std::atomic<bool> hideLength{false};     // and without saying how long it is
  std::atomic<bool> redirect{false};       // sends every request elsewhere
  std::atomic<bool> rejectKey{false};
  std::atomic<int> streamStatus{0};        // answers streams with this status and no sound
  std::atomic<long long> stallAfter{-1};   // sound stops coming after this many bytes, the connection stays
  std::atomic<long long> dropAfter{-1};    // the connection ends after this many bytes, once
  std::atomic<int> bytesPerSecond{0};      // slow
  std::atomic<double> delay{0};            // before each stream answers
  // What an original turned into MP3 on the way sounds like; empty refuses.
  std::string transcoded;

private:
  void Handle(const HttpRequest& request, HttpReply& reply);
  void Stream(const HttpRequest& request, HttpReply& reply);
  std::vector<MusicTrack> tracks_;
  std::unique_ptr<HttpServer> http_;
};

// A made-up library: several artists, albums from every decade since the sixties, and the scripts a
// real one has. The songs have no sound until they are given a `file`.
std::vector<MusicTrack> Library();
std::string AudioFile(const std::string& name); // one of tests/audio
// A cover: two colours chosen by `seed`, as a picture Windows can read.
std::string CoverPicture(const std::string& seed, int size);

} // namespace fake
