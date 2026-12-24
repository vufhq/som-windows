#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "async.h"

// HTTP over WinHTTP's asynchronous mode: a request holds no thread while it waits, so a long stream
// or a slow server never keeps artwork or an API call from starting. Results arrive on the UI thread
// through the async queue.
namespace som::net {

enum class Error {
  None,
  Cancelled,
  TimedOut,      // no answer in time, or it stalled
  Offline,       // this PC has no network
  CannotResolve, // no such host
  CannotConnect,
  Blocked,       // Windows Firewall or another security program won't let som connect
  ConnectionLost,
  Secure,        // TLS: the certificate or the handshake
  BadUrl,
  Other,
};

// Who is asking decides how long to wait, whether redirects are followed, and what is kept. Each has
// its own connections, so a busy one can't hold another up.
enum class Client {
  General,     // Apple's catalog, LRCLIB, artwork: 20 s without progress, 40 s in all; waits for a connection; cached on disk
  MusicServer, // the listener's server: 4 s and 8 s; no redirects, cookies or cache
  Account,     // Supabase: 15 s and 30 s; no redirects, cookies or cache
  MusicStream, // songs from the listener's server: 15 s without progress, no limit in all
  Download,    // app updates: 30 s without progress, no limit in all
};

using Headers = std::vector<std::pair<std::string, std::string>>;

struct Request {
  std::string url;
  std::string method = "GET";
  Headers headers;
  std::string body;
  double timeout = 0; // seconds without progress, instead of the client's own
};

struct Response {
  int status = 0; // 0 when no answer came; `error` says why
  std::string body;
  Error error = Error::None;
  Headers headers;

  // A header's value, whatever its capitals; empty when it isn't there.
  std::string Header(std::string_view name) const;
};

using Callback = std::function<void(Response&)>;
using Id = uint64_t; // 0 is none

void Init(); // before any request; calling it again does nothing
void Shutdown();

// `onWorker` runs first, on a worker thread (decoding a picture, say); then `done` on the UI thread.
Id Send(Client client, Request request, Callback done, Callback onWorker = {});
// `done` still runs, with Error::Cancelled.
void Cancel(Id id);

Task<Response> Fetch(Client client, Request request, CancelToken cancel = {});

inline Id Get(std::string url, Callback done, Callback onWorker = {}, Client client = Client::General) {
  Request request;
  request.url = std::move(url);
  return Send(client, std::move(request), std::move(done), std::move(onWorker));
}

// A response as it arrives. Everything is called on a network thread, one call at a time.
class Sink {
public:
  enum class Flow { Continue, Pause, Stop };
  virtual ~Sink() = default;
  virtual Flow OnHeaders(const Response& head) = 0; // status and headers
  virtual Flow OnData(const char* data, size_t size) = 0;
  // Exactly once, whether it finished, failed or was cancelled. Nothing follows it.
  virtual void OnDone(Error error) = 0;
};
Id Stream(Client client, Request request, std::shared_ptr<Sink> sink);
void Resume(Id id); // carries on after Flow::Pause

// The PC joined another network: requests waiting for a connection try again now.
void NetworkChanged();
// Whether Windows reports any network at all.
bool HasNetwork();

std::string UrlEncode(std::string_view s); // everything but RFC 3986's unreserved characters

} // namespace som::net
