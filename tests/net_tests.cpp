#include "test.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include "fake_http.h"
#include "http_cache.h"
#include "net.h"

using namespace som;
using fake::HttpReply;
using fake::HttpRequest;
using fake::HttpServer;
using net::Client;
using net::Error;

static net::Response Do(Client client, net::Request request, double seconds = 12) { return test::Wait(net::Fetch(client, std::move(request)), seconds); }
static net::Response Do(Client client, const std::string& url) { net::Request r; r.url = url; return Do(client, std::move(r)); }

// A port nothing listens on.
static int DeadPort() { HttpServer s([](const HttpRequest&, HttpReply&) {}); const int port = s.Port(); s.Stop(); return port; }

TEST(net, SendsMethodHeadersAndBody) {
  HttpServer server([](const HttpRequest&, HttpReply& reply) { reply.Full(201, "application/json", "{\"ok\":true}", {{"X-Kind", "test"}}); });
  net::Request r;
  r.url = server.Url("/rest/v1/things?on=1");
  r.method = "PATCH";
  r.headers = {{"apikey", "k"}, {"Content-Type", "application/json"}};
  r.body = "{\"name\":\"é\"}";
  const auto answer = Do(Client::Account, r);
  CHECK_EQ(answer.status, 201);
  CHECK(answer.error == Error::None);
  CHECK_EQ(answer.body, std::string("{\"ok\":true}"));
  CHECK_EQ(answer.Header("x-kind"), std::string("test"));
  const auto seen = server.Requests();
  REQUIRE(seen.size() == 1);
  CHECK_EQ(seen[0].method, std::string("PATCH"));
  CHECK_EQ(seen[0].target, std::string("/rest/v1/things?on=1"));
  CHECK_EQ(seen[0].Header("apikey"), std::string("k"));
  CHECK_EQ(seen[0].body, std::string("{\"name\":\"é\"}"));
}

TEST(net, LongAddressesAreNotCutShort) {
  HttpServer server([](const HttpRequest& r, HttpReply& reply) { reply.Full(200, "text/plain", std::to_string(r.target.size())); });
  const std::string path = "/" + std::string(9000, 'a') + "?q=" + std::string(3000, 'b');
  CHECK_EQ(Do(Client::Account, server.Url(path)).body, std::to_string(path.size()));
}

TEST(net, AnIPv6AddressWorks) {
  HttpServer server([](const HttpRequest&, HttpReply& reply) { reply.Full(200, "text/plain", "six"); }, 0, true);
  if (!server.Port()) return; // a PC with IPv6 turned off
  CHECK_EQ(Do(Client::MusicServer, server.Url("/")).body, std::string("six"));
}

// An answer already here when it is asked for arrives on the thread that asks, inside WinHTTP's own call. That once
// left the thread that keeps the time and the one with the answer waiting for each other, for good.
TEST(net, ThousandsOfQuickAnswersNeverLockUp) {
  HttpServer server([](const HttpRequest&, HttpReply& reply) { reply.Full(200, "text/plain", "ok"); });
  int left = 6000, right = 0;
  const std::string url = server.Url("/");
  std::function<void()> next = [&] {
    if (left == 0) return;
    --left;
    net::Send(Client::MusicServer, {.url = url}, [&](net::Response& r) {
      if (r.body == "ok") ++right;
      next();
    });
  };
  for (int i = 0; i < 24; ++i) next();
  CHECK(test::Until([&] { return right == 6000; }, 60));
}

TEST(net, ErrorsCanBeToldApart) {
  CHECK(Do(Client::MusicServer, "http://127.0.0.1:" + std::to_string(DeadPort()) + "/").error == Error::CannotConnect);
  CHECK(Do(Client::MusicServer, "http://som-test.invalid/").error == Error::CannotResolve);
  CHECK(Do(Client::MusicServer, "not a url").error == Error::BadUrl);
  CHECK(Do(Client::MusicServer, "ftp://127.0.0.1/").error == Error::BadUrl);
  HttpServer dropping([](const HttpRequest&, HttpReply& reply) { reply.Head(200, {}, 1000); reply.Send("half"); reply.Drop(); });
  const auto lost = Do(Client::MusicServer, dropping.Url("/"));
  CHECK(lost.error == Error::ConnectionLost);
  CHECK_EQ(lost.status, 0);
  CHECK(lost.body.empty());
  net::Request sneaky;
  sneaky.url = dropping.Url("/");
  sneaky.headers = {{"X", "a\r\nInjected: yes"}};
  CHECK(Do(Client::MusicServer, sneaky).error == Error::BadUrl);
}

TEST(net, HttpsToAPlainServerFailsWithoutAnAnswer) {
  HttpServer plain([](const HttpRequest&, HttpReply& reply) { reply.Full(200, "text/plain", "hello"); });
  std::string url = plain.Url("/");
  url.insert(4, "s");
  // Windows reports a handshake that is hung up on as a failed connection.
  const auto r = Do(Client::MusicServer, url);
  CHECK(r.error == Error::CannotConnect || r.error == Error::Secure || r.error == Error::ConnectionLost);
  CHECK_EQ(r.status, 0);
}

TEST(net_time, MusicServerGivesUpAfterFourSecondsOfSilence) {
  HttpServer silent([](const HttpRequest&, HttpReply& reply) { reply.Wait(20); });
  const double start = async::Now();
  const auto r = Do(Client::MusicServer, silent.Url("/"));
  const double took = async::Now() - start;
  CHECK(r.error == Error::TimedOut);
  CHECK(took > 3.8 && took < 5);
}

TEST(net_total, MusicServerGivesUpAfterEightSecondsInAll) {
  HttpServer trickle([](const HttpRequest&, HttpReply& reply) {
    reply.Head(200, {}, 1000);
    for (int i = 0; i < 60 && reply.Send("."); ++i) reply.Wait(0.4);
  });
  const double start = async::Now();
  const auto r = Do(Client::MusicServer, trickle.Url("/"));
  const double took = async::Now() - start;
  CHECK(r.error == Error::TimedOut);
  CHECK(took > 7.8 && took < 9);
}

TEST(net, ARequestCanHaveItsOwnTimeout) {
  HttpServer silent([](const HttpRequest&, HttpReply& reply) { reply.Wait(20); });
  net::Request r;
  r.url = silent.Url("/");
  r.timeout = 0.3;
  const double start = async::Now();
  CHECK(Do(Client::MusicServer, r).error == Error::TimedOut);
  CHECK(async::Now() - start < 1.5);
}

TEST(net, OnlyTheGeneralClientFollowsRedirects) {
  HttpServer other([](const HttpRequest&, HttpReply& reply) { reply.Full(200, "text/plain", "elsewhere"); });
  HttpServer server([&](const HttpRequest&, HttpReply& reply) { reply.Full(302, "", "", {{"Location", other.Url("/there")}}); });
  for (Client client : {Client::MusicServer, Client::MusicStream, Client::Account}) {
    net::Request r;
    r.url = server.Url("/");
    r.headers = {{"CF-Access-Client-Secret", "hush"}};
    CHECK_EQ(Do(client, r).status, 302);
  }
  CHECK_EQ(other.Requests().size(), (size_t)0); // the token never left
  CHECK_EQ(Do(Client::General, server.Url("/")).body, std::string("elsewhere"));
}

TEST(net, MusicServerSendsBackNoCookies) {
  HttpServer server([](const HttpRequest&, HttpReply& reply) { reply.Full(200, "text/plain", "x", {{"Set-Cookie", "id=1; Path=/"}}); });
  Do(Client::MusicServer, server.Url("/a"));
  Do(Client::MusicServer, server.Url("/b"));
  for (const auto& r : server.Requests()) CHECK_EQ(r.Header("cookie"), std::string());
}

TEST(net, CancelAnswersAtOnceAndOnlyOnce) {
  HttpServer silent([](const HttpRequest&, HttpReply& reply) { reply.Wait(20); });
  int answers = 0;
  Error error = Error::None;
  net::Request r;
  r.url = silent.Url("/");
  const net::Id id = net::Send(Client::General, r, [&](net::Response& a) { ++answers; error = a.error; });
  test::Until([&] { return silent.Count("/") == 1; });
  const double start = async::Now();
  net::Cancel(id);
  net::Cancel(id);
  CHECK(test::Until([&] { return answers == 1; }));
  CHECK(async::Now() - start < 0.5);
  CHECK(error == Error::Cancelled);
  const CancelToken token = CancelToken::Make();
  const auto task = net::Fetch(Client::General, r, token);
  token.Cancel();
  CHECK(test::Wait(task).error == Error::Cancelled);
}

TEST(net, SlowRequestsDontHoldOthersUp) {
  test::NewProfile();
  HttpServer slow([](const HttpRequest&, HttpReply& reply) { reply.Wait(20); });
  HttpServer quick([](const HttpRequest&, HttpReply& reply) { reply.Full(200, "text/plain", "quick"); });
  std::vector<net::Id> held;
  for (int i = 0; i < 40; ++i) {
    net::Request r;
    r.url = slow.Url("/" + std::to_string(i));
    held.push_back(net::Send(i % 2 ? Client::MusicStream : Client::General, r, {}));
  }
  const double start = async::Now();
  CHECK_EQ(Do(Client::General, quick.Url("/")).body, std::string("quick"));
  CHECK_EQ(Do(Client::MusicServer, quick.Url("/")).body, std::string("quick"));
  CHECK(async::Now() - start < 1);
  for (net::Id id : held) net::Cancel(id);
}

TEST(net, AStoppedServerDoesntCrashALargeDownload) {
  const std::string megabytes(12 << 20, 'z');
  HttpServer server([&](const HttpRequest&, HttpReply& reply) { reply.Full(200, "application/octet-stream", megabytes); });
  const auto r = Do(Client::General, server.Url("/big"));
  CHECK_EQ(r.body.size(), megabytes.size()); // read in one go, without recursing out of stack
}

namespace {
struct Collector : net::Sink {
  std::mutex mutex;
  std::string data;
  int status = 0, done = 0;
  size_t pauseAt = 0;
  bool stopAtHead = false;
  Error error = Error::None;
  Flow OnHeaders(const net::Response& head) override { std::lock_guard l(mutex); status = head.status; return stopAtHead ? Flow::Stop : Flow::Continue; }
  Flow OnData(const char* bytes, size_t size) override {
    std::lock_guard l(mutex);
    data.append(bytes, size);
    if (pauseAt && data.size() >= pauseAt) { pauseAt = 0; return Flow::Pause; }
    return Flow::Continue;
  }
  void OnDone(Error e) override { std::lock_guard l(mutex); ++done; error = e; }
  int Done() { std::lock_guard l(mutex); return done; }
  size_t Size() { std::lock_guard l(mutex); return data.size(); }
};
} // namespace

TEST(net, AStreamPausesResumesAndEndsOnce) {
  std::string body(3 << 20, '\0');
  for (size_t i = 0; i < body.size(); ++i) body[i] = (char)(i * 31 >> 3);
  HttpServer server([&](const HttpRequest&, HttpReply& reply) { reply.Full(200, "audio/flac", body); });
  auto sink = std::make_shared<Collector>();
  sink->pauseAt = 1 << 20;
  net::Request r;
  r.url = server.Url("/song");
  const net::Id id = net::Stream(Client::MusicStream, r, sink);
  CHECK(test::Until([&] { return sink->Size() >= (1 << 20); }));
  Sleep(100);
  const size_t held = sink->Size();
  CHECK(held < (1 << 20) + 200000); // nothing more until asked
  CHECK_EQ(sink->Done(), 0);
  net::Resume(id);
  CHECK(test::Until([&] { return sink->Done() == 1; }));
  CHECK(sink->data == body);
  CHECK(sink->error == Error::None);
  auto refused = std::make_shared<Collector>();
  refused->stopAtHead = true;
  net::Stream(Client::MusicStream, r, refused);
  CHECK(test::Until([&] { return refused->Done() == 1; }));
  CHECK(refused->data.empty());
}

TEST(net, CatalogAnswersAreKeptAsLongAsTheServerSays) {
  test::NewProfile();
  std::atomic<int> version{1};
  HttpServer server([&](const HttpRequest& r, HttpReply& reply) {
    if (r.path == "/fresh") reply.Full(200, "text/plain", "v" + std::to_string(version), {{"Cache-Control", "public, max-age=600"}});
    else if (r.path == "/never") reply.Full(200, "text/plain", "v" + std::to_string(version), {{"Cache-Control", "no-store"}, {"ETag", "\"a\""}});
    else if (r.Header("if-none-match") == "\"a\"") reply.Full(304, "", "", {{"ETag", "\"a\""}});
    else reply.Full(200, "text/plain", "checked", {{"ETag", "\"a\""}, {"Cache-Control", "no-cache"}});
  });
  for (const char* path : {"/fresh", "/never", "/etag"}) {
    version = 1;
    Do(Client::General, server.Url(path));
    version = 2;
    // The file is written just before the answer is handed over, so it is there now.
    const auto again = Do(Client::General, server.Url(path));
    CHECK_EQ(again.status, 200);
    CHECK_EQ(again.body, std::string(path == std::string("/fresh") ? "v1" : path == std::string("/never") ? "v2" : "checked"));
  }
  CHECK_EQ(server.Count("/fresh"), 1);
  CHECK_EQ(server.Count("/never"), 2);
  CHECK_EQ(server.Count("/etag"), 2);
  // The listener's server is never cached, whatever it says.
  Do(Client::MusicServer, server.Url("/fresh"));
  CHECK_EQ(server.Count("/fresh"), 2);
}

TEST(net, CacheLifetimesFollowHttp) {
  using net::cache::Lifetime;
  CHECK_EQ(Lifetime({{"cache-control", "public, max-age=300"}, {"Age", "100"}}), 200.0);
  CHECK_EQ(Lifetime({{"Cache-Control", "No-Store"}}), -1.0);
  CHECK_EQ(Lifetime({{"Cache-Control", "no-cache, max-age=50"}}), 0.0);
  CHECK_EQ(Lifetime({}), 0.0);
  CHECK_EQ(Lifetime({{"Date", "Wed, 23 Dec 2026 10:00:00 GMT"}, {"Expires", "Wed, 23 Dec 2026 11:00:00 GMT"}}), 3600.0);
}

TEST(net, UrlEncodeLeavesOnlyUnreservedCharacters) {
  CHECK_EQ(net::UrlEncode("AZaz09-._~"), std::string("AZaz09-._~"));
  CHECK_EQ(net::UrlEncode("a b+c&d=e/é\"%"), std::string("a%20b%2Bc%26d%3De%2F%C3%A9%22%25"));
}
