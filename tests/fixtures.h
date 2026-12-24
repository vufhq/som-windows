#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "async.h"
#include "json.h"
#include "model.h"
#include "net.h"

// What several groups of tests share.
namespace fixtures {

inline som::Song MakeSong(int64_t id, int64_t album = 0) {
  som::Song s;
  s.id = id;
  s.title = "Song " + std::to_string(id);
  s.artist = "Artist";
  s.albumId = album ? album : id;
  s.album = "Album " + std::to_string(s.albumId);
  s.durationMs = 180'000;
  return s;
}

inline std::vector<int64_t> Ids(const std::vector<som::Song>& songs) { std::vector<int64_t> out; for (const auto& s : songs) out.push_back(s.id); return out; }
inline std::vector<int64_t> Ids(const std::vector<som::Album>& albums) { std::vector<int64_t> out; for (const auto& a : albums) out.push_back(a.id); return out; }

// Answers GETs by hand: each waits until the test replies.
struct FakeWeb {
  struct Asked { std::string url; som::CancelToken cancel; som::async::Promise<som::net::Response> answer; };
  std::vector<Asked> asked;
  som::Task<som::net::Response> Get(std::string url, som::CancelToken cancel) {
    asked.push_back({std::move(url), cancel, {}});
    return asked.back().answer.GetTask();
  }
  void Reply(size_t i, int status, std::string body = {}) {
    som::net::Response r;
    r.status = status;
    r.body = std::move(body);
    if (!status) r.error = som::net::Error::ConnectionLost;
    asked.at(i).answer.Resolve(std::move(r));
  }
  void ReplyLast(int status, std::string body = {}) { Reply(asked.size() - 1, status, std::move(body)); }
  // The index of the first request whose address contains this; -1 when none does.
  int Find(const std::string& part) const {
    for (size_t i = 0; i < asked.size(); ++i) if (asked[i].url.find(part) != std::string::npos) return (int)i;
    return -1;
  }
  std::function<som::Task<som::net::Response>(std::string, som::CancelToken)> Fetch() {
    return [this](std::string url, som::CancelToken cancel) { return Get(std::move(url), cancel); };
  }
};

} // namespace fixtures
