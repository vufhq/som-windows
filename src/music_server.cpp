#include "music_server.h"
#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <unordered_set>
#include "json.h"
#include "lyrics.h"
#include "text.h"

namespace som {
namespace {

using Kind = MusicServer::Outcome::Kind;
using Verdict = MusicServer::ConnectionResult;
constexpr double kForever = -HUGE_VAL;
constexpr size_t kParseHere = 32 * 1024; // anything longer is read off the UI thread

bool Digits(std::string_view s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }); }

std::vector<std::string_view> Split(std::string_view s, char separator) {
  std::vector<std::string_view> out;
  for (size_t at = 0;;) {
    const size_t end = s.find(separator, at);
    out.push_back(s.substr(at, end == std::string_view::npos ? end : end - at));
    if (end == std::string_view::npos) return out;
    at = end + 1;
  }
}

// Characters that would break out of an address, or that no address has as they are.
std::string Escape(std::string_view s) {
  std::string out;
  for (unsigned char c : s) {
    if (c > 0x20 && c < 0x7F && !strchr("\"<>\\^`{|}", c)) out += (char)c;
    else { char hex[4]; snprintf(hex, sizeof hex, "%%%02X", c); out += hex; }
  }
  return out;
}

// Splits http(s)://host[:port][/path][?query]. False for anything else.
bool ParseUrl(std::string_view url, MusicServer::Address& out, std::string* query = nullptr) {
  const size_t mark = url.find("://");
  if (mark == std::string_view::npos) return false;
  out = {};
  out.scheme = text::Lower(url.substr(0, mark));
  if (out.scheme != "http" && out.scheme != "https") return false;
  std::string_view rest = url.substr(mark + 3);
  const size_t end = rest.find_first_of("/?#");
  std::string_view authority = rest.substr(0, end);
  rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end);
  if (rest.find('#') != std::string_view::npos || authority.find('@') != std::string_view::npos) return false;
  if (const size_t q = rest.find('?'); q != std::string_view::npos) {
    if (!query) return false;
    *query = rest.substr(q + 1);
    rest = rest.substr(0, q);
  }
  size_t colon;
  if (authority.starts_with('[')) {
    const size_t close = authority.find(']');
    if (close == std::string_view::npos || (close + 1 < authority.size() && authority[close + 1] != ':')) return false;
    colon = close + 1 < authority.size() ? close + 1 : std::string_view::npos;
  } else colon = authority.find(':');
  if (colon != std::string_view::npos) {
    const std::string_view port = authority.substr(colon + 1);
    int value = 0;
    if (!port.empty()) {
      if (!Digits(port) || std::from_chars(port.data(), port.data() + port.size(), value).ec != std::errc() || value > 65535) return false;
      out.port = value;
    }
    authority = authority.substr(0, colon);
  }
  if (authority.empty() || std::any_of(authority.begin(), authority.end(), [](unsigned char c) { return c <= 0x20 || c == 0x7F || strchr("\"<>\\^`{|}", c); })) return false;
  out.host = authority;
  out.path = Escape(rest);
  return true;
}

// 10/8, 172.16/12, 192.168/16, 127/8, 169.254/16 and 100.64/10, which Tailscale uses.
bool IsPrivateV4(const int (&b)[4]) {
  return b[0] == 10 || b[0] == 127 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168) ||
         (b[0] == 169 && b[1] == 254) || (b[0] == 100 && b[1] >= 64 && b[1] <= 127);
}

// ::1, unique local fc00::/7 (Tailscale's fd7a:… among them) and link-local fe80::/10.
bool IsPrivateV6(std::string_view host) {
  const std::string_view address = host.substr(0, host.find('%'));
  if (address == "::1") return true;
  const std::string_view first = address.substr(0, address.find(':'));
  unsigned value = 0;
  if (first.empty() || first.size() > 4) return false;
  const auto r = std::from_chars(first.data(), first.data() + first.size(), value, 16);
  if (r.ec != std::errc() || r.ptr != first.data() + first.size()) return false;
  return (value & 0xFE00) == 0xFC00 || (value & 0xFFC0) == 0xFE80;
}

// Text, or a number as text: early Subsonic servers send IDs as numbers.
std::optional<std::string> Text(const json::Value& v) {
  if (v.IsString() || v.IsExactInt()) return v.Str();
  return std::nullopt;
}

std::optional<int> Number(const json::Value& v) {
  if (v.IsNumber()) return (int)std::clamp(v.Num(), (double)INT_MIN, (double)INT_MAX);
  if (!v.IsString()) return std::nullopt;
  const std::string s = v.Str();
  int n = 0;
  const char* begin = s.data() + (s.starts_with('+') ? 1 : 0);
  const auto r = std::from_chars(begin, s.data() + s.size(), n);
  return r.ec == std::errc() && r.ptr == s.data() + s.size() ? std::optional(n) : std::nullopt;
}

std::vector<MusicServer::Entry::Name> Names(const json::Value& v) {
  std::vector<MusicServer::Entry::Name> out;
  for (const json::Value& item : v.Items()) {
    if (!item.IsObject()) return {};
    out.push_back({Text(item["id"]), Text(item["name"])});
  }
  return out;
}

json::Value NamesJson(const std::vector<MusicServer::Entry::Name>& names) {
  json::Value list = json::Value::Array();
  for (const auto& n : names) {
    json::Value v = json::Value::Object();
    if (n.id) v.Set("id", *n.id);
    if (n.name) v.Set("name", *n.name);
    list.Push(std::move(v));
  }
  return list;
}

MusicServer::Outcome ReadAnswer(int status, const std::string& body) {
  MusicServer::Outcome out;
  bool ok = false;
  const json::Value root = json::Value::Parse(body, &ok);
  const json::Value& r = root["subsonic-response"];
  if (!ok || !r["status"].IsString()) {
    out.kind = status == 200 ? Kind::Invalid : Kind::Http;
    out.status = status;
    return out;
  }
  out.kind = r["status"].Str() == "ok" ? Kind::Ok : Kind::Failed;
  out.status = status;
  MusicServer::Response& a = out.response;
  a.errorCode = (int)r["error"]["code"].Int();
  a.errorMessage = r["error"]["message"].Str();
  a.type = r["type"].Str();
  a.serverVersion = r["serverVersion"].Str();
  a.username = r["tokenInfo"]["username"].Str();
  for (const json::Value& e : r["openSubsonicExtensions"].Items()) a.extensions.push_back(e["name"].Str());
  for (const json::Value& s : r["searchResult3"]["song"].Items())
    if (auto entry = MusicServer::Entry::Parse(s)) a.songs.push_back(std::move(*entry));
  if (const json::Value& scan = r["scanStatus"]; scan.IsObject()) {
    a.scanStatus.emplace();
    a.scanStatus->scanning = scan["scanning"].Bool();
    if (scan["lastScan"].IsString()) a.scanStatus->lastScan = scan["lastScan"].Str();
  }
  return out;
}

// Only the API key signs in: sending u, p, t or s beside it is refused.
MusicServer::Query Common(const std::string& apiKey, bool wantsJson) {
  MusicServer::Query q = {{"apiKey", apiKey}, {"v", MusicServer::kApiVersion}, {"c", MusicServer::kClientName}};
  if (wantsJson) q.push_back({"f", "json"});
  return q;
}

std::string Build(const std::string& endpoint, const MusicServer::Query& query, const MusicServer::Route& route) {
  std::string url = route.base.Str() + "/rest/" + endpoint + "?";
  for (size_t i = 0; i < query.size(); ++i) url += (i ? "&" : "") + net::UrlEncode(query[i].first) + "=" + net::UrlEncode(query[i].second);
  return url;
}

Verdict NetworkResult(net::Error error) {
  return {error == net::Error::Blocked ? Verdict::Kind::LocalNetworkDenied : Verdict::Kind::Unreachable};
}

} // namespace

// --- Settings -------------------------------------------------------------------------------------

std::string MusicServer::Address::Str() const {
  return scheme + "://" + host + (port ? ":" + std::to_string(*port) : "") + path;
}

std::optional<MusicServer::AccessToken> MusicServer::AccessToken::Make(std::string_view id, std::string_view secret) {
  AccessToken t{text::TrimLines(id), text::TrimLines(secret)};
  if (t.clientId.empty() || t.clientSecret.empty()) return std::nullopt;
  return t;
}

std::optional<MusicServer::Address> MusicServer::Configuration::BaseUrl(std::string_view address, std::string_view defaultScheme) {
  std::string s = text::TrimLines(address);
  if (s.empty()) return std::nullopt;
  if (s.find("://") == std::string::npos) s = std::string(defaultScheme) + "://" + s;
  while (s.ends_with('/')) s.pop_back();
  Address out;
  if (!ParseUrl(s, out)) return std::nullopt;
  return out;
}

std::optional<MusicServer::Configuration> MusicServer::Configuration::Make(std::string_view home, std::string_view away, std::string_view apiKey,
                                                                           const std::optional<AccessToken>& access) {
  Configuration c;
  c.apiKey = text::TrimLines(apiKey);
  if (c.apiKey.empty()) return std::nullopt;
  if (auto url = BaseUrl(home); url && !NeedsSecureConnection(*url)) c.routes.push_back({Route::Kind::Home, *url, {}});
  if (auto url = BaseUrl(away, "https"); url && !NeedsSecureConnection(*url) && (c.routes.empty() || c.routes[0].base != *url))
    c.routes.push_back({Route::Kind::Away, *url, access ? access->AsHeaders() : Headers{}});
  if (c.routes.empty()) return std::nullopt;
  return c;
}

bool MusicServer::NeedsSecureConnection(const Address& address) {
  if (address.scheme != "http") return false;
  std::string host = text::Lower(address.host);
  if (host.starts_with('[') && host.ends_with(']')) host = host.substr(1, host.size() - 2);
  if (host.ends_with('.')) host.pop_back();
  if (host.empty()) return true;
  if (host.find(':') != std::string::npos) return !IsPrivateV6(host);
  const auto parts = Split(host, '.');
  if (parts.size() == 4 && std::all_of(parts.begin(), parts.end(), Digits)) {
    int bytes[4];
    for (int i = 0; i < 4; ++i) {
      // "010" is 8 to Windows and 10 to a reader, so an address written that way isn't trusted.
      if (parts[i].size() > 3 || (parts[i].size() > 1 && parts[i][0] == '0')) return true;
      std::from_chars(parts[i].data(), parts[i].data() + parts[i].size(), bytes[i]);
      if (bytes[i] > 255) return true;
    }
    return !IsPrivateV4(bytes);
  }
  // Windows also reads "134744072" and "0x8080808" as the address 8.8.8.8, so a name can't be a number.
  if (parts.size() == 1) return Digits(host) || host.starts_with("0x");
  return !host.ends_with(".local");
}

// --- URLs -----------------------------------------------------------------------------------------

std::string MusicServer::StreamUrl(const std::string& id, const Configuration& c, const Route* route) {
  Query q = {{"id", id}};
  for (auto& item : Common(c.apiKey, false)) q.push_back(std::move(item));
  q.push_back({"format", "raw"}); // the original file
  return Build("stream", q, route ? *route : c.routes[0]);
}

std::string MusicServer::TranscodedStreamUrl(const std::string& url) {
  const size_t mark = url.find('?');
  if (mark == std::string::npos) return {};
  std::string out = url.substr(0, mark + 1);
  bool raw = false;
  for (std::string_view item : Split(std::string_view(url).substr(mark + 1), '&')) {
    if (item == "format=raw") raw = true;
    const std::string_view name = item.substr(0, item.find('='));
    if (name == "format" || name == "maxBitRate" || name == "estimateContentLength") continue;
    out += std::string(item) + "&";
  }
  return raw ? out + "format=mp3&maxBitRate=320&estimateContentLength=true" : "";
}

std::string MusicServer::Url(const std::string& endpoint, const std::string& apiKey, const Route& route, const Query& parameters) {
  Query q = Common(apiKey, true);
  q.insert(q.end(), parameters.begin(), parameters.end());
  return Build(endpoint, q, route);
}

std::string MusicServer::IdentityUrl(const Route& route) {
  return Build("getOpenSubsonicExtensions", {{"v", kApiVersion}, {"c", kClientName}, {"f", "json"}}, route);
}

net::Request MusicServer::RequestFor(std::string url, const Route& route, double timeout) {
  net::Request r;
  r.url = std::move(url);
  r.headers = route.headers;
  r.timeout = timeout;
  return r;
}

bool MusicServer::Belongs(const std::string& url, const Route& route) {
  Address a;
  std::string query;
  if (!ParseUrl(url, a, &query)) return false;
  const Address& b = route.base;
  if (a.scheme != b.scheme || text::Lower(a.host) != text::Lower(b.host) || a.port != b.port) return false;
  return b.path.empty() || a.path == b.path || a.path.starts_with(b.path + "/");
}

MusicServer::Headers MusicServer::HeadersFor(const std::string& url) const {
  if (configuration_)
    for (const Route& r : configuration_->routes) if (Belongs(url, r)) return r.headers;
  return {};
}

// --- Entries --------------------------------------------------------------------------------------

std::optional<MusicServer::Entry> MusicServer::Entry::Parse(const json::Value& v) {
  const auto id = Text(v["id"]), title = Text(v["title"]);
  if (!id || !title) return std::nullopt;
  Entry e;
  e.id = *id;
  e.title = *title;
  e.artist = Text(v["artist"]);
  e.artistId = Text(v["artistId"]);
  e.displayArtist = Text(v["displayArtist"]);
  e.artists = Names(v["artists"]);
  e.album = Text(v["album"]);
  e.albumId = Text(v["albumId"]);
  e.displayAlbumArtist = Text(v["displayAlbumArtist"]);
  e.albumArtists = Names(v["albumArtists"]);
  e.duration = Number(v["duration"]);
  e.track = Number(v["track"]);
  e.discNumber = Number(v["discNumber"]);
  e.year = Number(v["year"]);
  e.genre = Text(v["genre"]);
  e.coverArt = Text(v["coverArt"]);
  return e;
}

json::Value MusicServer::Entry::Json() const {
  json::Value v = json::Value::Object();
  const auto text = [&](const char* key, const std::optional<std::string>& s) { if (s) v.Set(key, *s); };
  const auto number = [&](const char* key, const std::optional<int>& n) { if (n) v.Set(key, *n); };
  v.Set("id", id).Set("title", title);
  text("artist", artist); text("artistId", artistId); text("displayArtist", displayArtist);
  if (!artists.empty()) v.Set("artists", NamesJson(artists));
  text("album", album); text("albumId", albumId); text("displayAlbumArtist", displayAlbumArtist);
  if (!albumArtists.empty()) v.Set("albumArtists", NamesJson(albumArtists));
  number("duration", duration); number("track", track); number("discNumber", discNumber); number("year", year);
  text("genre", genre); text("coverArt", coverArt);
  return v;
}

std::vector<std::string> MusicServer::Entry::ArtistNames() const {
  std::vector<std::string> out;
  if (artist) out.push_back(*artist);
  if (displayArtist) out.push_back(*displayArtist);
  for (const Name& n : artists) if (n.name) out.push_back(*n.name);
  return out;
}

std::vector<std::string> MusicServer::Entry::AlbumArtistNames() const {
  std::vector<std::string> out;
  if (displayAlbumArtist) out.push_back(*displayAlbumArtist);
  for (const Name& n : albumArtists) if (n.name) out.push_back(*n.name);
  return out;
}

const MusicServer::Entry* MusicServer::Pick(const std::vector<Entry>& entries, const Song& song, double tolerance) {
  std::vector<const Entry*> list;
  for (const Entry& e : entries) list.push_back(&e);
  return Pick(list, song, tolerance);
}

const MusicServer::Entry* MusicServer::Pick(const std::vector<const Entry*>& entries, const Song& song, double tolerance) {
  using lyrics::CleanTitle;
  const std::string title = text::Normalize(CleanTitle(song.title)), full = text::Normalize(song.title);
  const std::string lead = text::Normalize(lyrics::LeadArtist(song.artist)), album = text::Normalize(CleanTitle(song.album));
  if (title.empty() || lead.empty()) return nullptr;

  std::unordered_set<std::string_view> seen;
  std::vector<const Entry*> candidates;
  for (const Entry* e : entries) {
    if (!seen.insert(e->id).second || text::Normalize(CleanTitle(e->title)) != title) continue;
    const auto names = e->ArtistNames();
    if (std::any_of(names.begin(), names.end(), [&](const std::string& n) { return text::ContainsWords(text::Normalize(n), lead); })) candidates.push_back(e);
  }
  const double length = song.Duration();
  if (!(length > 0)) return candidates.size() == 1 ? candidates[0] : nullptr;
  const Entry* best = nullptr;
  std::pair<int, int> bestRank;
  for (const Entry* e : candidates) {
    if (!e->duration || std::fabs(*e->duration - length) > tolerance) continue;
    const bool exactTitle = text::Normalize(e->title) == full;
    const bool sameAlbum = !album.empty() && text::Normalize(CleanTitle(e->album.value_or(""))) == album;
    const std::pair<int, int> rank{exactTitle ? 0 : 1, sameAlbum ? 0 : 1};
    if (!best || rank < bestRank) { best = e; bestRank = rank; }
  }
  return best;
}

// --- Looking songs up -----------------------------------------------------------------------------

MusicServer::MusicServer(Request request, std::function<double()> now)
    : request_(request ? std::move(request) : Request(FetchFromServer)), now_(now ? std::move(now) : async::Now), pausedUntil_(kForever), routeChosenAt_(kForever) {}

void MusicServer::SetConfig(std::optional<Configuration> configuration) {
  if (configuration == configuration_) return;
  configuration_ = std::move(configuration);
  Reset();
}

Task<net::Response> MusicServer::FetchFromServer(net::Request request, CancelToken cancel) {
  return net::Fetch(net::Client::MusicServer, std::move(request), cancel);
}

Task<MusicServer::Resolution> MusicServer::Resolve(Song song) {
  using R = Resolution::Kind;
  if (!configuration_) co_return Resolution{};
  const Configuration configuration = *configuration_;
  const int settings = settings_;
  auto route = co_await ChooseRoute();
  // The listener changed their settings meanwhile: this answers a question nobody asks now.
  if (settings != settings_) co_return Resolution{};
  if (!route) co_return Resolution{R::ServerError};
  if (const auto it = cache_.find(song.id); it != cache_.end()) co_return Resolved(it->second, configuration, *route);

  const std::string title = lyrics::CleanTitle(song.title), artist = lyrics::LeadArtist(song.artist);
  std::vector<std::string> queries;
  if (!text::Trim(artist).empty()) queries.push_back(title + " " + artist);
  queries.push_back(title);
  for (const std::string& query : queries) {
    const auto answer = co_await Ask("search3", {{"query", query}, {"songCount", "10"}, {"artistCount", "0"}, {"albumCount", "0"}}, configuration, *route);
    if (!answer) co_return Resolution{};
    if (answer->outcome.kind != Kind::Ok) { Pause(); co_return Resolution{R::ServerError}; }
    route = answer->route;
    if (const Entry* entry = Pick(answer->outcome.response.songs, song)) {
      cache_[song.id] = entry->id;
      co_return Resolved(entry->id, configuration, *route);
    }
  }
  cache_[song.id] = std::nullopt;
  co_return Resolution{};
}

MusicServer::Resolution MusicServer::Resolved(const Cached& cached, const Configuration& configuration, const Route& route) const {
  if (!cached) return {};
  // If som has moved to the other address meanwhile, the stream comes from there.
  return {Resolution::Kind::Match, StreamUrl(*cached, configuration, route_ ? &*route_ : &route)};
}

Task<MusicServer::Resolution> MusicServer::Stream(std::string id) {
  if (!configuration_) co_return Resolution{};
  const Configuration configuration = *configuration_;
  const int settings = settings_;
  const auto route = co_await ChooseRoute();
  if (settings != settings_) co_return Resolution{};
  if (!route) co_return Resolution{Resolution::Kind::ServerError};
  co_return Resolution{Resolution::Kind::Match, StreamUrl(id, configuration, &*route)};
}

Task<MusicServer::Listing> MusicServer::ListSongs(int offset, int count) {
  using L = Listing::Kind;
  if (!configuration_) co_return Listing{L::Unavailable};
  const Configuration configuration = *configuration_;
  const int settings = settings_;
  const auto route = co_await ChooseRoute();
  if (settings != settings_) co_return Listing{L::Unavailable};
  if (!route) co_return Listing{L::Failed};
  auto answer = co_await Ask("search3", {{"query", "\"\""}, {"songCount", std::to_string(count)}, {"songOffset", std::to_string(offset)},
                                         {"artistCount", "0"}, {"albumCount", "0"}}, configuration, *route);
  if (!answer) co_return Listing{L::Unavailable};
  if (answer->outcome.kind != Kind::Ok) co_return Listing{L::Failed};
  co_return Listing{L::Songs, std::move(answer->outcome.response.songs)};
}

Task<std::optional<MusicServer::ScanStatus>> MusicServer::GetScanStatus() {
  if (!configuration_) co_return std::nullopt;
  const Configuration configuration = *configuration_;
  const int settings = settings_;
  const auto route = co_await ChooseRoute();
  if (settings != settings_ || !route) co_return std::nullopt;
  const auto answer = co_await Ask("getScanStatus", {}, configuration, *route);
  if (!answer || answer->outcome.kind != Kind::Ok) co_return std::nullopt;
  co_return answer->outcome.response.scanStatus.value_or(ScanStatus{});
}

Task<std::optional<std::string>> MusicServer::CoverArt(std::string id, int size) {
  if (!configuration_) co_return std::nullopt;
  const Configuration configuration = *configuration_;
  const int settings = settings_;
  const auto route = co_await ChooseRoute();
  if (settings != settings_ || !route) co_return std::nullopt;
  Query q = {{"id", id}, {"size", std::to_string(size)}};
  for (auto& item : Common(configuration.apiKey, false)) q.push_back(std::move(item));
  net::Response r = co_await request_(RequestFor(Build("getCoverArt", q, *route), *route), {});
  if (settings != settings_ || r.status != 200 || r.body.empty()) co_return std::nullopt;
  // A Subsonic error comes as JSON or XML instead of a picture.
  if (r.body[0] == '{' || r.body[0] == '<') co_return std::nullopt;
  co_return std::move(r.body);
}

Task<std::optional<MusicServer::Answer>> MusicServer::Ask(std::string endpoint, Query parameters, Configuration configuration, Route route) {
  const int settings = settings_;
  Outcome outcome = co_await Call(RequestFor(Url(endpoint, configuration.apiKey, route, parameters), route), request_);
  if (settings != settings_) co_return std::nullopt;
  if (outcome.kind != Kind::Network) co_return Answer{std::move(outcome), route};
  const auto next = co_await RouteFailed(route);
  if (settings != settings_) co_return std::nullopt;
  if (!next) co_return Answer{std::move(outcome), route};
  Outcome retried = co_await Call(RequestFor(Url(endpoint, configuration.apiKey, *next, parameters), *next), request_);
  if (settings != settings_) co_return std::nullopt;
  co_return Answer{std::move(retried), *next};
}

Task<MusicServer::Outcome> MusicServer::Call(net::Request request, Request send, CancelToken cancel) {
  net::Response r = co_await send(std::move(request), cancel);
  if (r.status == 0) { Outcome o; o.kind = Kind::Network; o.error = r.error; co_return o; }
  if (r.body.size() < kParseHere) co_return ReadAnswer(r.status, r.body);
  co_return co_await async::OnWorker([status = r.status, body = std::move(r.body)] { return ReadAnswer(status, body); });
}

// --- Choosing an address --------------------------------------------------------------------------

void MusicServer::StreamFailed() {
  const auto failed = route_ ? route_ : lastRoute_;
  if (!configuration_ || configuration_->routes.size() < 2 || !failed) { Pause(); return; }
  route_.reset();
  FindRoute(failed);
}

void MusicServer::NetworkMayHaveChanged() {
  if (probing_) return;
  route_.reset();
  pausedUntil_ = kForever;
}

void MusicServer::NetworkChanged() {
  if (!configuration_) return;
  ++network_;
  probing_.reset(); // a check under way answers for the old network
  route_.reset();
  pausedUntil_ = kForever;
  FindRoute(std::nullopt);
}

// The address in use, unless it's time to look for home again; otherwise whichever answers, home first.
Task<std::optional<MusicServer::Route>> MusicServer::ChooseRoute() {
  using Found = Task<std::optional<Route>>;
  if (probing_) return *probing_;
  if (now_() < pausedUntil_ || !configuration_) return Found::Of(std::nullopt);
  if (route_) {
    const bool awayFromHome = route_->kind == Route::Kind::Away && configuration_->routes[0].kind == Route::Kind::Home;
    if (!awayFromHome || now_() - routeChosenAt_ < kHomeRecheck) return Found::Of(route_);
  }
  return FindRoute(std::nullopt);
}

// The address in use stopped answering. Another is tried at once; with none left, lookups pause.
Task<std::optional<MusicServer::Route>> MusicServer::RouteFailed(Route failed) {
  if (!configuration_ || configuration_->routes.size() < 2) { Pause(); return Task<std::optional<Route>>::Of(std::nullopt); }
  route_.reset();
  return FindRoute(failed);
}

Task<std::optional<MusicServer::Route>> MusicServer::FindRoute(std::optional<Route> excluding) {
  if (probing_) return *probing_;
  std::vector<Route> routes = configuration_ ? configuration_->routes : std::vector<Route>{};
  const bool only = routes.size() == 1;
  if (excluding) std::erase(routes, *excluding);
  probing_ = async::Spawn([this, routes, only, apiKey = configuration_ ? configuration_->apiKey : "", settings = settings_, network = network_,
                           send = request_]() -> Task<std::optional<Route>> {
    const RaceResult race = co_await Race((int)routes.size(), kHomeGrace, [&](int i, CancelToken cancel) { return ProbeRoute(routes[i], apiKey, only, send, cancel); });
    if (settings != settings_) co_return std::nullopt;
    if (network != network_) { // the PC changed networks meanwhile: the check for the new one answers instead
      if (!probing_) co_return std::nullopt;
      const auto newer = *probing_;
      co_return co_await newer;
    }
    probing_.reset();
    for (size_t i = 0; i < routes.size(); ++i)
      if (routes[i].kind == Route::Kind::Home && race.results[i]) localNetworkDenied_ = *race.results[i] == Probe::LocalNetworkDenied;
    if (race.winner < 0) { Pause(); co_return std::nullopt; }
    Use(routes[race.winner]);
    co_return routes[race.winner];
  });
  return *probing_;
}

// Whether som can use a route from here. A plain-http address must first show, without the key, that a
// Subsonic server answers there; on someone else's network that address may be anything. With two
// addresses an https one is pinged to see whether it can be reached; a lone one is just used.
Task<MusicServer::Probe> MusicServer::ProbeRoute(Route route, std::string apiKey, bool isOnlyRoute, Request send, CancelToken cancel) {
  if (!route.IsCleartext() && isOnlyRoute) co_return Probe::Answers;
  net::Request request = route.IsCleartext() ? RequestFor(IdentityUrl(route), route, kCheckTimeout) : RequestFor(Url("ping", apiKey, route), route);
  const Outcome outcome = co_await Call(std::move(request), send, cancel);
  if (outcome.kind == Kind::Network && outcome.error == net::Error::Blocked) co_return Probe::LocalNetworkDenied;
  co_return outcome.IsSubsonic() ? Probe::Answers : Probe::Silent;
}

Task<MusicServer::RaceResult> MusicServer::Race(int count, double grace, std::function<Task<Probe>(int, CancelToken)> ask) {
  struct State {
    RaceResult result;
    async::Promise<RaceResult> done;
    CancelToken cancel = CancelToken::Make();
    async::TimerId timer = 0;
    void Finish(int winner) {
      if (done.Resolved()) return;
      if (timer) async::CancelTimer(timer);
      result.winner = winner;
      done.Resolve(result);
      cancel.Cancel();
    }
    int FirstAnswer(size_t from = 0) const {
      for (size_t i = from; i < result.results.size(); ++i) if (result.results[i] == Probe::Answers) return (int)i;
      return -1;
    }
  };
  if (count <= 0) return Task<RaceResult>::Of({});
  auto state = std::make_shared<State>();
  state->result.results.resize(count);
  const auto report = [state, grace](int index, Probe probe) {
    if (state->done.Resolved()) return;
    state->result.results[index] = probe;
    for (size_t i = 0; i < state->result.results.size(); ++i) {
      const auto& r = state->result.results[i];
      if (!r) { // an earlier address hasn't answered yet; give it a moment if a later one has
        if (state->FirstAnswer(i + 1) >= 0 && !state->timer)
          state->timer = async::After(grace, [state] { state->Finish(state->FirstAnswer()); });
        return;
      }
      if (*r == Probe::Answers) return state->Finish((int)i);
    }
    state->Finish(-1);
  };
  for (int i = 0; i < count; ++i) {
    [](std::function<Task<Probe>(int, CancelToken)> ask, int index, CancelToken cancel, std::function<void(int, Probe)> report) -> Task<void> {
      report(index, co_await ask(index, cancel));
    }(ask, i, state->cancel, report);
  }
  return state->done.GetTask();
}

void MusicServer::Use(const Route& found) {
  const auto previous = lastRoute_;
  if (previous && *previous != found) ++generation_;
  route_ = lastRoute_ = found;
  routeChosenAt_ = now_();
  pausedUntil_ = kForever;
  if (!previous || !configuration_) return;
  // A less preferred address taking over means the one before it stopped answering.
  const auto& routes = configuration_->routes;
  const auto was = std::find(routes.begin(), routes.end(), *previous), is = std::find(routes.begin(), routes.end(), found);
  if (was != routes.end() && is != routes.end() && was < is && onRouteLost) onRouteLost(*previous);
}

void MusicServer::Pause() {
  pausedUntil_ = now_() + kCooldown;
  route_.reset();
}

void MusicServer::Reset() {
  ++generation_;
  ++settings_;
  cache_.clear();
  pausedUntil_ = routeChosenAt_ = kForever;
  route_.reset();
  lastRoute_.reset();
  probing_.reset();
  localNetworkDenied_ = false;
}

// --- Connection test ------------------------------------------------------------------------------

std::string MusicServer::ConnectionResult::Message() const {
  switch (kind) {
    case Kind::Connected:
      return "Connected" + (user.empty() ? "" : " as " + user) + (server.empty() ? "" : " to " + server) + ". Songs in your library will play from your server.";
    case Kind::KeyRejected:
      return "The server didn't accept this API key. If you've tested several times in a row, wait 20 seconds and test once more: Navidrome turns every key away "
             "for a moment after repeated failures. Otherwise create a new key in Navidrome under your user menu → Players & API keys.";
    case Kind::Unreachable: return "Couldn't reach the server at this address. Check the address and that the server is running.";
    case Kind::LocalNetworkDenied:
      return "Windows Firewall is keeping som off your network. Allow som in Windows Security → Firewall & network protection → Allow an app through firewall, then try again.";
    case Kind::NoApiKeySupport:
      return "This server doesn't support API keys. som needs Navidrome 0.65 or later, or another OpenSubsonic server with API key sign-in.";
    case Kind::InsecureAddress:
      return "Plain http:// only works for an address on your home network, like http://192.168.1.2:4533. Anywhere else, use an https:// address so your key is "
             "encrypted on the way.";
    case Kind::AccessDenied:
      return "Cloudflare Access turned som away. Check the service token's client ID and secret, and that the application has a Service Auth policy that includes "
             "the token.";
    case Kind::Redirected:
      return "This address redirects somewhere else, and som doesn't follow redirects. Enter the address it ends up at, starting with https://.";
    case Kind::NotSubsonic:
      return "Something answered at that address, but it isn't a Subsonic server. Check the address and port (Navidrome uses 4533).";
    case Kind::InvalidAddress: return "Enter the server's address, like http://192.168.1.2:4533 at home or https://music.example.com away.";
    case Kind::MissingKey: return "Enter an API key from Navidrome (your user menu → Players & API keys).";
    case Kind::Failed: return message.empty() ? "The server returned an error." : "The server returned an error: " + message;
  }
  return {};
}

Task<MusicServer::ConnectionResult> MusicServer::TestConnection(std::string address, std::string apiKey, Route::Kind kind, std::optional<AccessToken> access,
                                                                Request request) {
  const auto base = Configuration::BaseUrl(address, kind == Route::Kind::Away ? "https" : "http");
  if (!base) co_return Verdict{Verdict::Kind::InvalidAddress};
  if (NeedsSecureConnection(*base)) co_return Verdict{Verdict::Kind::InsecureAddress};
  const std::string key = text::TrimLines(apiKey);
  if (key.empty()) co_return Verdict{Verdict::Kind::MissingKey};
  if (!request) request = FetchFromServer;
  const Route route{kind, *base, kind == Route::Kind::Away && access ? access->AsHeaders() : Headers{}};

  std::optional<Outcome> extensions;
  if (route.IsCleartext()) {
    Outcome check = co_await Call(RequestFor(IdentityUrl(route), route), request);
    if (check.kind == Kind::Network) co_return NetworkResult(check.error);
    if (check.kind == Kind::Http || check.kind == Kind::Invalid) co_return Classify(check, nullptr);
    if (check.kind == Kind::Ok) extensions = std::move(check);
  }
  const Outcome ping = co_await Call(RequestFor(Url("ping", key, route), route), request);
  if (ping.kind == Kind::Network) co_return NetworkResult(ping.error);
  if (!extensions) extensions = co_await Call(RequestFor(Url("getOpenSubsonicExtensions", key, route), route), request);
  Verdict result = Classify(ping, &*extensions, !route.headers.empty());
  // Whose key it is, so the listener can see they pasted the right one. Never asked again on failure:
  // Navidrome counts every rejected key toward a short lockout.
  if (!result.IsSuccess()) co_return result;
  const Outcome token = co_await Call(RequestFor(Url("tokenInfo", key, route), route), request);
  if (token.kind == Kind::Ok) result.user = token.response.username;
  co_return result;
}

MusicServer::ConnectionResult MusicServer::Classify(const Outcome& ping, const Outcome* extensions, bool usesAccess) {
  const bool supportsKeys = extensions && extensions->kind == Kind::Ok &&
      std::find(extensions->response.extensions.begin(), extensions->response.extensions.end(), "apiKeyAuthentication") != extensions->response.extensions.end();
  switch (ping.kind) {
    case Kind::Network: return NetworkResult(ping.error);
    case Kind::Ok: {
      if (!supportsKeys) return {Verdict::Kind::NoApiKeySupport};
      const std::string& type = ping.response.type;
      std::string name = type.empty() ? "" : text::Upper(text::Prefix(type, 1)) + type.substr(text::Prefix(type, 1).size());
      if (!ping.response.serverVersion.empty()) name += (name.empty() ? "" : " ") + ping.response.serverVersion;
      return {Verdict::Kind::Connected, name};
    }
    case Kind::Failed:
      if (!supportsKeys) return {Verdict::Kind::NoApiKeySupport};
      if (ping.response.errorCode >= 40 && ping.response.errorCode <= 44) return {Verdict::Kind::KeyRejected};
      return {Verdict::Kind::Failed, "", "", ping.response.errorMessage};
    case Kind::Http: {
      const bool redirect = ping.status >= 300 && ping.status < 400;
      if (usesAccess && (redirect || ping.status == 401 || ping.status == 403)) return {Verdict::Kind::AccessDenied};
      return {redirect ? Verdict::Kind::Redirected : Verdict::Kind::NotSubsonic};
    }
    case Kind::Invalid: break;
  }
  return {Verdict::Kind::NotSubsonic};
}

} // namespace som
