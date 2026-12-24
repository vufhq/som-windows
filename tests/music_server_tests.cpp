#include "test.h"
#include "fake_subsonic.h"

using namespace som;
using namespace fixtures;
using S = std::string;
using M = MusicServer;
using RK = M::Resolution::Kind;
using CK = M::ConnectionResult::Kind;
using Kind = M::Route::Kind;

namespace som {
static std::ostream& operator<<(std::ostream& out, const M::Resolution& r) { return out << (int)r.kind << " " << r.url; }
static std::ostream& operator<<(std::ostream& out, const M::ConnectionResult& r) { return out << (int)r.kind << " server=" << r.server << " user=" << r.user << " " << r.message; }
}

static M::Resolution Match(const S& url) { return {RK::Match, url}; }
static S PickId(const std::vector<M::Entry>& entries, const Song& song) { const auto* e = M::Pick(entries, song); return e ? e->id : ""; }

TEST(music_server, StreamURLsAreBuiltAndPercentEncoded) {
  const auto c = ServerConfig();
  const S stream = M::StreamUrl("tr/ack 1&2", c);
  CHECK_EQ(stream, kServer + "/rest/stream?id=tr%2Fack%201%262&apiKey=" + kEncodedKey + "&v=1.16.1&c=som&format=raw");
  CHECK_EQ(M::StreamUrl("1", ServerConfig("https://music.example.com/navidrome/", "abc")),
           S("https://music.example.com/navidrome/rest/stream?id=1&apiKey=abc&v=1.16.1&c=som&format=raw"));
  const S mp3 = M::TranscodedStreamUrl(stream);
  CHECK_EQ(mp3, kServer + "/rest/stream?id=tr%2Fack%201%262&apiKey=" + kEncodedKey + "&v=1.16.1&c=som&format=mp3&maxBitRate=320&estimateContentLength=true");
  CHECK_EQ(M::TranscodedStreamUrl(mp3), S(""));
  CHECK_EQ(M::Url("search3", c.apiKey, c.routes[0], {{"query", "Don't Stop & Go"}}),
           kServer + "/rest/search3?apiKey=" + kEncodedKey + "&v=1.16.1&c=som&f=json&query=Don%27t%20Stop%20%26%20Go");
}

TEST(music_server, AddressesAreNormalized) {
  const auto base = [](const S& s) { const auto a = M::Configuration::BaseUrl(s); return a ? a->Str() : S("none"); };
  CHECK_EQ(base(" 10.20.30.40:4533/ "), kServer);
  CHECK_EQ(base("HTTPS://music.example.com/"), S("https://music.example.com"));
  CHECK_EQ(base("ftp://10.20.30.40"), S("none"));
  CHECK_EQ(base("  "), S("none"));
  CHECK_EQ(base(kServer + "/?u=me"), S("none"));
  CHECK_EQ(base("http://me:secret@10.20.30.40"), S("none"));
  CHECK_EQ(base("http://"), S("none"));
  CHECK_EQ(base("http://two words"), S("none"));
  CHECK_EQ(base("http://nas:port"), S("none"));
  CHECK_EQ(base("[fd00::12]:4533"), S("http://[fd00::12]:4533"));
  CHECK_EQ(base("nas/müsic"), S("http://nas/m%C3%BCsic"));
  CHECK(!M::Configuration::Make(kServer, "", "  "));
}

TEST(music_server, MatchingNeedsTheCleanedTitleLeadArtistAndLength) {
  const Song song = CatalogSong("Don’t Stop Me Now (feat. Someone) [2011 Remaster]", "Queen & Friend", "Album 1", 209'400);
  const auto one = [&](const S& title, const S& artist, std::optional<int> seconds) { return PickId({MakeEntry("a", title, artist, "Album 1", seconds)}, song); };
  CHECK_EQ(one("Dont Stop Me Now!", "QUEEN", 212), S("a"));
  CHECK_EQ(one("Don't Stop Me Now (Remastered)", "Queen", 207), S("a"));
  CHECK_EQ(one("Don't Stop Me Now", "Queen", 213), S(""));
  CHECK_EQ(one("Don't Stop Me", "Queen", 209), S(""));
  CHECK_EQ(one("Don't Stop Me Now", "Friend", 209), S(""));
  CHECK_EQ(one("Don't Stop Me Now", "Queensryche", 209), S(""));
  CHECK_EQ(one("Don't Stop Me Now", "Queen", std::nullopt), S(""));
  CHECK_EQ(PickId({MakeEntry("a", "Cafe del Mar", "Energy 52")}, CatalogSong("Café Del Mar", "Energy 52")), S("a"));
  M::Entry listed = MakeEntry("a", "Song", "Various");
  listed.artists = {{std::nullopt, "Lead"}};
  CHECK_EQ(PickId({listed}, CatalogSong("Song", "Lead feat. Other")), S("a"));
  CHECK_EQ(PickId({MakeEntry("a", "夜に駆ける", "YOASOBI")}, CatalogSong("夜に駆ける", "ＹＯＡＳＯＢＩ")), S("a"));
}

TEST(music_server, EquallyGoodCopiesGoToTheFirstListed) {
  const Song song = CatalogSong("Song", "Artist", "First Album");
  const auto own = MakeEntry("own", "Song", "Artist", "First Album (Deluxe Edition)"), hits = MakeEntry("hits", "Song", "Artist", "Greatest Hits");
  const auto hits2 = MakeEntry("hits2", "Song", "Artist", "Greatest Hits", 181);
  CHECK_EQ(PickId({hits, own}, song), S("own"));
  CHECK_EQ(PickId({MakeEntry("live", "Song (Live)", "Artist", "Live", 181), MakeEntry("studio", "Song", "Artist", "Other", 179)}, song), S("studio"));
  CHECK_EQ(PickId({hits, hits2}, song), S("hits"));
  CHECK_EQ(PickId({hits2, hits}, song), S("hits2"));
  CHECK_EQ(PickId({own, own}, song), S("own"));
}

TEST(music_server, WithoutACatalogLengthOnlyALoneCandidateCounts) {
  const Song song = CatalogSong("Song", "Artist", "Album 1", 0);
  const auto a = MakeEntry("a", "Song", "Artist", "Album 1", 100);
  CHECK_EQ(PickId({a}, song), S("a"));
  CHECK_EQ(PickId({a, MakeEntry("b", "Other")}, song), S("a"));
  CHECK_EQ(PickId({a, MakeEntry("b", "Song")}, song), S(""));
}

TEST(music_server, LooksUpWithTheLeadArtistThenTheTitleAloneAndRemembers) {
  FakeServer server;
  server.entries = {MakeEntry("x1", "Halo", "Beyonce", "I Am", 261)};
  M music(server.Fetch());
  Song halo = CatalogSong("Halo (Live)", "Beyoncé & Band", "Album 1", 261'000);
  halo.id = 7;
  CHECK(test::Wait(music.Resolve(halo)).kind == RK::NoMatch); // no server set up: nothing is asked
  CHECK(server.requests.empty());
  music.SetConfig(ServerConfig());
  CHECK_EQ(test::Wait(music.Resolve(halo)), Match(StreamUrl("x1")));
  CHECK_EQ(server.Queries(), (std::vector<S>{"Halo Beyoncé", "Halo"}));
  CHECK_EQ(test::Wait(music.Resolve(halo)), Match(StreamUrl("x1")));
  CHECK_EQ(server.requests.size(), size_t(2));
  Song missing = MakeSong(8);
  missing.title = "Not Here";
  CHECK(test::Wait(music.Resolve(missing)).kind == RK::NoMatch);
  const size_t asked = server.requests.size();
  CHECK(test::Wait(music.Resolve(missing)).kind == RK::NoMatch);
  CHECK_EQ(server.requests.size(), asked);
  for (const Asked& r : server.requests) {
    CHECK(r.host == "10.20.30.40" && r.path == "/rest/search3" && r.Query("apiKey") == kKey);
    CHECK(r.Query("songCount") == "10" && r.Query("albumCount") == "0" && r.Query("artistCount") == "0");
    for (const char* secret : {"u", "p", "t", "s"}) CHECK(!r.query.contains(secret));
  }
  music.SetConfig(std::nullopt);
  CHECK(test::Wait(music.Resolve(halo)).kind == RK::NoMatch);
  CHECK_EQ(server.requests.size(), asked);
}

TEST(music_server, ServerErrorsPauseLookupsForAMinute) {
  FakeServer server;
  server.isDown = true;
  double now = 1000;
  M music(server.Fetch(), [&] { return now; });
  music.SetConfig(ServerConfig());
  const auto resolve = [&](int64_t id) { return test::Wait(music.Resolve(MakeSong(id))); };
  CHECK(resolve(1).kind == RK::ServerError);
  CHECK(server.checks.size() == 1 && server.requests.empty());
  server.isDown = false;
  server.Add(MakeSong(2));
  now += 59;
  CHECK(resolve(2).kind == RK::ServerError);
  CHECK(server.checks.size() == 1 && server.requests.empty());
  now += 2;
  CHECK_EQ(resolve(2), Match(StreamUrl("lib-2")));
  // A search that fails pauses lookups too, even for songs already found.
  server.isDown = true;
  CHECK(resolve(3).kind == RK::ServerError);
  server.isDown = false;
  CHECK(resolve(2).kind == RK::ServerError);
  now += 61;
  CHECK_EQ(resolve(2), Match(StreamUrl("lib-2")));
  // So does a stream that wouldn't start; coming back to the app tries again at once.
  music.StreamFailed();
  CHECK(resolve(2).kind == RK::ServerError);
  music.NetworkMayHaveChanged();
  CHECK_EQ(resolve(2), Match(StreamUrl("lib-2")));
  music.StreamFailed();
  music.SetConfig(ServerConfig(kServer, "another"));
  CHECK(resolve(2).kind != RK::ServerError);
}

namespace {
// A server that answers ping and the extensions check as told.
struct Told {
  S ping, extensions; // members of the answer; an empty ping is a 404 page
  net::Error failure = net::Error::None;
  std::vector<Asked> sent;
  M::Request Fetch() {
    return [this](net::Request r, CancelToken) {
      const Asked a(r);
      sent.push_back(a);
      using T = Task<net::Response>;
      if (failure != net::Error::None) return T::Of(NoAnswer(failure));
      if (a.Ends("ping")) return T::Of(ping.empty() ? Answer(404, "<html>Not here</html>") : Subsonic(ping));
      if (a.Ends("tokenInfo")) return T::Of(Subsonic(R"("status":"failed","error":{"code":0})"));
      return T::Of(Subsonic(extensions.empty() ? R"("status":"failed","error":{"code":0,"message":"Unknown"})" : "\"status\":\"ok\",\"openSubsonicExtensions\":[" + extensions + "]"));
    };
  }
};
M::ConnectionResult Test(M::Request request, const S& address = kServer, const S& key = kKey, Kind kind = Kind::Home, std::optional<M::AccessToken> access = {}) {
  return test::Wait(M::TestConnection(address, key, kind, access, std::move(request)));
}
}

TEST(music_server, ConnectionTestExplainsEachOutcome) {
  const S ok = R"("status":"ok","type":"navidrome","serverVersion":"0.65.0","openSubsonic":true)";
  const S keys = R"({"name":"formPost","versions":[1]},{"name":"apiKeyAuthentication","versions":[1]})";
  const auto failed = [](int code) { return "\"status\":\"failed\",\"error\":{\"code\":" + std::to_string(code) + ",\"message\":\"No\"}"; };
  const auto test = [](const S& ping, const S& extensions, net::Error failure = net::Error::None) { Told t{ping, extensions, failure}; return Test(t.Fetch()); };
  CHECK_EQ(test(ok, keys), (M::ConnectionResult{CK::Connected, "Navidrome 0.65.0"}));
  CHECK(test(failed(44), keys).kind == CK::KeyRejected);
  CHECK(test(failed(40), keys).kind == CK::KeyRejected);
  CHECK_EQ(test(failed(30), keys).Message(), S("The server returned an error: No"));
  CHECK(test(failed(10), "").kind == CK::NoApiKeySupport);
  CHECK(test(ok, R"({"name":"formPost"})").kind == CK::NoApiKeySupport);
  CHECK(test("", "").kind == CK::NotSubsonic);
  CHECK(test(ok, keys, net::Error::TimedOut).kind == CK::Unreachable);
  CHECK(test(ok, keys, net::Error::Offline).kind == CK::Unreachable);
  CHECK(test(ok, keys, net::Error::Blocked).kind == CK::LocalNetworkDenied);
  // Plain http:// to the internet would carry the key unencrypted: nothing is sent.
  Told refuse;
  CHECK(Test(refuse.Fetch(), "http://music.example.com:4533").kind == CK::InsecureAddress);
  CHECK(Test(refuse.Fetch(), "http://203.0.113.7:4533").kind == CK::InsecureAddress);
  CHECK(Test(refuse.Fetch(), "").kind == CK::InvalidAddress);
  CHECK(Test(refuse.Fetch(), kServer, " ").kind == CK::MissingKey);
  CHECK(refuse.sent.empty());
}

TEST(music_server, APlainHTTPAddressIsAskedWhatItIsBeforeItGetsTheKey) {
  std::vector<Asked> sent;
  // A router's login page, say, at the home address on someone else's network.
  const M::Request router = [&](net::Request r, CancelToken) { sent.emplace_back(r); return Task<net::Response>::Of(Answer(200, "<html>Sign in</html>")); };
  CHECK(Test(router).kind == CK::NotSubsonic);
  CHECK_EQ(sent.size(), size_t(1));
  // The app itself never sends a search there either.
  M music(router);
  music.SetConfig(ServerConfig());
  CHECK(test::Wait(music.Resolve(MakeSong(1))).kind == RK::ServerError);
  CHECK_EQ(sent.size(), size_t(2));
  for (const Asked& a : sent) CHECK(a.url.find(kEncodedKey) == S::npos && !a.query.contains("apiKey") && a.path == "/rest/getOpenSubsonicExtensions");
  // An https address proves who it is with its certificate, so there is nothing to ask first.
  Told tls{R"("status":"ok")", R"({"name":"apiKeyAuthentication"})"};
  CHECK_EQ(Test(tls.Fetch(), "https://music.example.com"), (M::ConnectionResult{CK::Connected}));
  std::vector<S> paths;
  for (const Asked& a : tls.sent) paths.push_back(a.path);
  CHECK_EQ(paths, (std::vector<S>{"/rest/ping", "/rest/getOpenSubsonicExtensions", "/rest/tokenInfo"}));
}

TEST(music_server, PlainHTTPIsOnlyForAddressesThatCantBeOnTheInternet) {
  const auto needs = [](const S& s) { const auto a = M::Configuration::BaseUrl(s); return a && M::NeedsSecureConnection(*a); };
  for (const S allowed : {"http://10.20.30.40:4533", "http://172.16.0.5", "http://172.31.255.1", "http://192.168.1.2:4533", "http://100.101.102.103:4533",
                          "http://127.0.0.1:4533", "http://169.254.10.1", "http://nas:4533", "http://nas.local:4533", "http://NAS.LOCAL.", "http://[fd00::12]:4533",
                          "http://[fd7a:115c:a1e0::1]:4533", "http://[fe80::1]:4533", "http://[::1]:4533", "https://music.example.com", "https://203.0.113.7"})
    if (needs(allowed)) test::Fail(__FILE__, __LINE__, allowed);
  for (const S refused : {"http://music.example.com", "http://203.0.113.7:4533", "http://8.8.8.8", "http://172.32.0.1", "http://100.128.0.1", "http://11.0.0.1",
                          "http://[2001:db8::1]:4533", "http://nas.example", "http://[::ffff:8.8.8.8]", "http://10.0.0.1.example.com", "http://10.0.0",
                          // Windows reads these as public addresses, whatever they look like.
                          "http://134744072", "http://0x08080808", "http://010.8.8.8", "http://10.256.0.1"})
    if (!needs(refused)) test::Fail(__FILE__, __LINE__, refused);
  // Such an address is dropped from the settings rather than used.
  CHECK(!M::Configuration::Make("http://203.0.113.7:4533", "", kKey));
  CHECK(!M::Configuration::Make("http://203.0.113.7:4533", "http://music.example.com", kKey));
}

TEST(music_server, TheAwayAddressDefaultsToHTTPSAndAloneGetsTheAccessToken) {
  CHECK(!M::AccessToken::Make(" ", "secret"));
  const auto token = M::AccessToken::Make(" id.access ", "s3cret\n");
  REQUIRE(token);
  const auto c = M::Configuration::Make(kServer, "music.example.com/navidrome/", kKey, token);
  REQUIRE(c && c->routes.size() == 2);
  CHECK(c->routes[0].kind == Kind::Home && c->routes[1].kind == Kind::Away);
  CHECK(c->routes[0].base.Str() == kServer && c->routes[1].base.Str() == "https://music.example.com/navidrome");
  CHECK(c->routes[0].headers.empty());
  CHECK(c->routes[1].headers == (M::Headers{{"CF-Access-Client-Id", "id.access"}, {"CF-Access-Client-Secret", "s3cret"}}));
  const auto awayOnly = M::Configuration::Make("", kAway, kKey);
  CHECK(awayOnly && awayOnly->routes.size() == 1 && awayOnly->routes[0].kind == Kind::Away && awayOnly->routes[0].headers.empty());

  M music;
  music.SetConfig(c);
  const S stream = M::StreamUrl("1", *c, &c->routes[1]);
  CHECK(stream.starts_with("https://music.example.com/navidrome/rest/stream?"));
  CHECK(music.HeadersFor(stream) == c->routes[1].headers);
  CHECK(music.HeadersFor(M::StreamUrl("1", *c)).empty());
  for (const S elsewhere : {"https://music.example.com.evil.example/navidrome/rest/stream", "https://music.example.com/other/rest/stream",
                            "http://music.example.com/navidrome/rest/stream", "https://music.example.com:8443/navidrome/rest/stream",
                            "https://music.example.com/navidromeX/rest/stream", "https://evil@music.example.com/navidrome/rest/stream"})
    if (!music.HeadersFor(elsewhere).empty()) test::Fail(__FILE__, __LINE__, elsewhere);
}

TEST(music_server, HomeIsUsedWhileItAnswersAndTheAwayAddressOtherwise) {
  TwoAddresses hosts;
  double now = 1000;
  M music(hosts.Fetch(), [&] { return now; });
  music.SetConfig(M::Configuration::Make(kServer, kAway, kKey, M::AccessToken::Make("id.access", "s3cret")));
  for (int id : {1, 2, 3}) hosts.server.Add(MakeSong(id));
  const auto resolve = [&](int64_t id) { return test::Wait(music.Resolve(MakeSong(id))); };
  const auto stream = [&](int id, bool away) { return Match(StreamUrl("lib-" + std::to_string(id), away ? kAway : kServer)); };

  // At home: the home address. Both are asked at once, so the away one only gets a ping.
  CHECK_EQ(resolve(1), stream(1, false));
  const auto home = hosts.At("10.20.30.40"), away = hosts.At("music.example.com");
  CHECK(!home.empty() && home[0].path == "/rest/getOpenSubsonicExtensions" && !home[0].query.contains("apiKey"));
  CHECK(away.size() == 1 && away[0].path == "/rest/ping");
  const int atHome = music.Generation();

  // Out of the house: the home address stops answering and the next lookup moves away.
  hosts.homeUp = false;
  CHECK_EQ(resolve(2), stream(2, true));
  CHECK(music.CurrentRoute() && music.CurrentRoute()->kind == Kind::Away);
  CHECK(music.Generation() > atHome);
  CHECK_EQ(resolve(1), stream(1, true)); // from memory, at the new address
  for (const Asked& a : hosts.At("music.example.com")) CHECK_EQ(a.Header("CF-Access-Client-Secret"), S("s3cret"));
  for (const Asked& a : hosts.At("10.20.30.40")) CHECK(a.headers.empty());

  // Back home: after five minutes the home address is tried again, and wins.
  hosts.homeUp = true;
  now += 299;
  CHECK_EQ(resolve(3), stream(3, true));
  now += 2;
  CHECK_EQ(resolve(3), stream(3, false));

  // A stream that stops starting from home moves to the away address at once.
  hosts.homeUp = false;
  music.StreamFailed();
  CHECK_EQ(resolve(1), stream(1, true));

  // Neither answering pauses lookups as before.
  hosts.awayUp = false;
  music.StreamFailed();
  CHECK(resolve(2).kind == RK::ServerError);
  hosts.homeUp = hosts.awayUp = true;
  CHECK(resolve(2).kind == RK::ServerError);
  now += 61;
  CHECK_EQ(resolve(2), stream(2, false));
}

TEST(music_server, AWorkingKeySaysWhoseItIsAndARejectedOneIsAskedOnce) {
  std::vector<S> paths;
  const auto server = [&](bool accepted) -> M::Request {
    return [&paths, accepted](net::Request r, CancelToken) {
      const Asked a(r);
      paths.push_back(a.path);
      const S who = R"("status":"ok","type":"navidrome","serverVersion":"0.65.0")";
      return Task<net::Response>::Of(a.Ends("getOpenSubsonicExtensions") ? Subsonic(who + R"(,"openSubsonicExtensions":[{"name":"apiKeyAuthentication"}])")
                                     : !accepted ? Subsonic(R"("status":"failed","error":{"code":44,"message":"Invalid API key"})")
                                     : a.Ends("tokenInfo") ? Subsonic(R"("status":"ok","tokenInfo":{"username":"alice"})") : Subsonic(who));
    };
  };
  const auto connected = Test(server(true));
  CHECK_EQ(connected, (M::ConnectionResult{CK::Connected, "Navidrome 0.65.0", "alice"}));
  CHECK(connected.Message().starts_with("Connected as alice to Navidrome 0.65.0."));
  paths.clear();
  const auto rejected = Test(server(false));
  CHECK(rejected.kind == CK::KeyRejected && rejected.Message().find("wait 20 seconds") != S::npos);
  std::erase(paths, S("/rest/getOpenSubsonicExtensions"));
  CHECK_EQ(paths, (std::vector<S>{"/rest/ping"})); // Navidrome locks every key out after repeated failures
}

TEST(music_server, BothAddressesAreAskedAtOnceAndHomeWinsIfItAnswersInTime) {
  using P = M::Probe;
  const auto ask = [](std::vector<std::pair<P, double>> answers) {
    return [answers](int i, CancelToken) -> Task<P> {
      const auto [probe, seconds] = answers[i];
      return [](P probe, double seconds) -> Task<P> { co_await async::Sleep(seconds); co_return probe; }(probe, seconds);
    };
  };
  CHECK_EQ(test::Wait(M::Race(2, 0.15, ask({{P::Answers, 0.06}, {P::Answers, 0}}))).winner, 0);
  const double start = async::Now();
  auto r = test::Wait(M::Race(2, 0.15, ask({{P::Answers, 5}, {P::Answers, 0}})));
  CHECK(r.winner == 1 && async::Now() - start < 2);
  CHECK(!r.results[0] && r.results[1] == P::Answers);
  r = test::Wait(M::Race(2, 5, ask({{P::LocalNetworkDenied, 0}, {P::Answers, 0.02}})));
  CHECK(r.winner == 1 && r.results[0] == P::LocalNetworkDenied && async::Now() - start < 3);
  CHECK_EQ(test::Wait(M::Race(2, 0.15, ask({{P::Silent, 0}, {P::Silent, 0}}))).winner, -1);
}

TEST(music_server, ANetworkChangeAsksTheAddressesAgainAtOnce) {
  TwoAddresses hosts;
  M music(hosts.Fetch());
  music.SetConfig(M::Configuration::Make(kServer, kAway, kKey));
  hosts.server.Add(MakeSong(1));
  std::vector<Kind> lost;
  music.onRouteLost = [&](const M::Route& r) { lost.push_back(r.kind); };
  CHECK(test::Wait(music.Resolve(MakeSong(1))).kind == RK::Match);
  const auto at = [&](Kind kind) { return test::Until([&] { return music.CurrentRoute() && music.CurrentRoute()->kind == kind; }, 2); };
  CHECK(at(Kind::Home));
  hosts.homeUp = false;
  music.NetworkChanged();
  CHECK(at(Kind::Away));
  CHECK(lost == std::vector<Kind>{Kind::Home});
  hosts.homeUp = true;
  music.NetworkChanged();
  CHECK(at(Kind::Home));
  CHECK(lost == std::vector<Kind>{Kind::Home}); // nothing is lost by moving back
}

TEST(music_server, CloudflareAccessRefusalsAreExplained) {
  const auto token = M::AccessToken::Make("id.access", "wrong");
  std::vector<Asked> seen;
  const auto gateway = [&](int status) -> M::Request {
    return [&seen, status](net::Request r, CancelToken) { seen.emplace_back(r); return Task<net::Response>::Of(Answer(status, "<html>Forbidden</html>")); };
  };
  for (int status : {302, 401, 403}) CHECK(Test(gateway(status), "music.example.com", kKey, Kind::Away, token).kind == CK::AccessDenied);
  for (const Asked& a : seen) CHECK(a.url.starts_with("https://") && a.Header("CF-Access-Client-Secret") == "wrong");
  CHECK(Test(gateway(301), kAway, kKey, Kind::Away).kind == CK::Redirected);
  // A home address never gets the token, even when one is set.
  seen.clear();
  Test(gateway(403), "https://home.example.com", kKey, Kind::Home, token);
  CHECK(!seen.empty());
  for (const Asked& a : seen) CHECK(a.headers.empty());
}

TEST(music_server, CoversComeOnlyFromTheServer) {
  FakeServer server;
  M music(server.Fetch());
  CHECK(!test::Wait(music.CoverArt("al-1", 300)) && server.seen.empty()); // without a server, nothing is asked
  music.SetConfig(M::Configuration::Make(kServer, kAway, kKey, M::AccessToken::Make("id.access", "s3cret-token")));
  server.unreachableHosts = {"10.20.30.40"};
  const auto data = test::Wait(music.CoverArt("al-1", 300));
  CHECK_EQ(data.value_or(""), S("\x89PNG"));
  REQUIRE(server.covers.size() == 1);
  const Asked& a = server.covers[0];
  CHECK(a.host == "music.example.com" && a.path == "/rest/getCoverArt" && a.Query("id") == "al-1" && a.Query("size") == "300");
  CHECK_EQ(a.Header("CF-Access-Client-Secret"), S("s3cret-token"));
  CHECK(!test::Wait(music.CoverArt("missing", 300))); // an error instead of a picture is no cover
}

TEST(music_server, AServerSongWithAnythingOddIsStillListed) {
  const auto parse = [](const S& s) { return M::Entry::Parse(json::Value::Parse(s)); };
  const auto e = parse(R"({"id": 42, "title": "Odd", "artist": "Someone", "year": "1999", "track": "3", "duration": 201.6, "discNumber": null, "artists": "not a list"})");
  REQUIRE(e);
  CHECK(e->id == "42" && e->title == "Odd" && e->artist == "Someone");
  CHECK(e->year == 1999 && e->track == 3 && e->duration == 201);
  CHECK(!e->discNumber && e->artists.empty());
  CHECK(!parse(R"({"id": "1"})"));
  CHECK(M::Entry::Parse(e->Json()) == e);
}
