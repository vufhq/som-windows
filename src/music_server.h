#pragma once
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "async.h"
#include "model.h"
#include "net.h"

namespace som {

// The listener's own music server: Navidrome 0.65+ or another OpenSubsonic server that accepts API keys.
//
// Every song som plays streams straight from this server. The addresses, the key and the access token
// are the listener's own settings: they go to that server and nowhere else, and are never logged.
//
// A server can have two addresses: one at home, used whenever it answers, and one for everywhere else.
// The key never crosses the internet in the clear: plain http:// is only accepted for an address on a
// private network, and even there som first asks, without the key, whether a Subsonic server is what
// answers. Both addresses are asked at once and home wins whenever it answers in time. When the PC
// changes networks the question is asked again straight away, and a song playing from an address that
// has stopped answering is told so through onRouteLost.
class MusicServer {
public:
  using Request = std::function<Task<net::Response>(net::Request request, CancelToken cancel)>;
  using Headers = net::Headers;

  // A web address in its parts. Only http and https, without a sign-in, query or fragment.
  struct Address {
    std::string scheme, host, path; // host with the brackets of an IPv6 one; path without a trailing slash
    std::optional<int> port;
    std::string Str() const;
    bool operator==(const Address&) const = default;
  };

  struct Route {
    enum class Kind { Home, Away };
    Kind kind = Kind::Home;
    Address base;
    Headers headers; // sent with every request there, never in a URL: a Cloudflare Access service token
    bool IsCleartext() const { return base.scheme == "http"; }
    bool operator==(const Route&) const = default;
  };

  // A Cloudflare Access service token, for an away address behind Cloudflare Access.
  struct AccessToken {
    std::string clientId, clientSecret;
    static std::optional<AccessToken> Make(std::string_view id, std::string_view secret); // both halves or nothing
    Headers AsHeaders() const { return {{"CF-Access-Client-Id", clientId}, {"CF-Access-Client-Secret", clientSecret}}; }
  };

  struct Configuration {
    std::vector<Route> routes; // home first, so it is used whenever it answers
    std::string apiKey;
    bool operator==(const Configuration&) const = default;

    // Nothing unless there is a key and at least one usable address. One that would carry the key over
    // the internet unencrypted is left out. The access token goes to the away address only.
    static std::optional<Configuration> Make(std::string_view home, std::string_view away, std::string_view apiKey,
                                             const std::optional<AccessToken>& access = {});
    // "192.168.1.2:4533" -> http://192.168.1.2:4533 (https:// for an away address). Keeps a path, for
    // servers behind a reverse proxy.
    static std::optional<Address> BaseUrl(std::string_view address, std::string_view defaultScheme = "http");
  };

  struct Resolution {
    enum class Kind { Match, NoMatch, ServerError }; // ServerError: it couldn't be asked, and lookups pause
    Kind kind = Kind::NoMatch;
    std::string url;
    bool operator==(const Resolution&) const = default;
  };

  // One song as the server lists it. Durations are whole seconds.
  struct Entry {
    struct Name { std::optional<std::string> id, name; bool operator==(const Name&) const = default; };
    std::string id, title;
    std::optional<std::string> artist, artistId, displayArtist;
    std::vector<Name> artists;
    std::optional<std::string> album, albumId, displayAlbumArtist;
    std::vector<Name> albumArtists; // so a compilation's songs can be told apart from the album's
    std::optional<int> duration, track, discNumber, year;
    std::optional<std::string> genre, coverArt;
    bool operator==(const Entry&) const = default;

    // Only the ID and title are needed: anything else of an unexpected type is left out.
    static std::optional<Entry> Parse(const json::Value& v);
    json::Value Json() const;
    std::vector<std::string> ArtistNames() const, AlbumArtistNames() const;
  };

  struct ScanStatus { bool scanning = false; std::optional<std::string> lastScan; };

  struct Response {
    int errorCode = 0;
    std::string errorMessage, type, serverVersion, username;
    std::vector<std::string> extensions;
    std::vector<Entry> songs;
    std::optional<ScanStatus> scanStatus;
  };

  struct Outcome {
    enum class Kind {
      Ok,
      Failed,  // status "failed", with its error code
      Http,    // an HTTP error with no Subsonic answer in it
      Invalid, // not a Subsonic answer at all
      Network,
    };
    Kind kind = Kind::Invalid;
    Response response;
    int status = 0;
    net::Error error = net::Error::None;
    bool IsSubsonic() const { return kind == Kind::Ok || kind == Kind::Failed; }
  };

  static constexpr const char* kApiVersion = "1.16.1";
  static constexpr const char* kClientName = "som";
  static constexpr double kCooldown = 60;      // how long lookups are skipped after the server fails to answer
  static constexpr double kHomeRecheck = 300;  // after this long away, home is tried again at the next lookup
  static constexpr double kCheckTimeout = 2;   // how long a plain-http address may take to say what it is
  static constexpr double kHomeGrace = 0.75;   // how much longer home gets once the away address has answered

  explicit MusicServer(Request request = {}, std::function<double()> now = {});
  MusicServer(const MusicServer&) = delete;

  // Changing the addresses, key or access token forgets everything looked up so far.
  const std::optional<Configuration>& Config() const { return configuration_; }
  void SetConfig(std::optional<Configuration> configuration);
  bool IsSetUp() const { return configuration_.has_value(); }

  // Bumped by every settings change, and whenever som moves between the home and away addresses, so
  // songs looked up before can be told apart and looked up again.
  int Generation() const { return generation_; }
  const std::optional<Route>& CurrentRoute() const { return route_; } // once one has answered
  // The last time home was asked, a firewall on this PC refused.
  bool LocalNetworkDenied() const { return localNetworkDenied_; }
  // `route` was in use and a less preferred one has taken over: streams from it should move.
  std::function<void(const Route&)> onRouteLost;

  // The listener's copy of a song, found by searching. Remembered after the first lookup. ServerIndex
  // answers without asking once it has the server's list; this is for before then.
  Task<Resolution> Resolve(Song song);
  // The stream for an entry already known to be the song, from the address in use.
  Task<Resolution> Stream(std::string entryId);

  struct Listing {
    enum class Kind { Songs, Failed, Unavailable }; // Unavailable: no server, or the settings changed meanwhile
    Kind kind = Kind::Failed;
    std::vector<Entry> songs;
  };
  // `count` songs from `offset`, through OpenSubsonic's empty search, which lists everything.
  Task<Listing> ListSongs(int offset, int count);
  // Nothing when it couldn't be asked.
  Task<std::optional<ScanStatus>> GetScanStatus();
  // A cover about `size` pixels across, as a picture file. The request is never cached or kept.
  Task<std::optional<std::string>> CoverArt(std::string id, int size);

  // A stream failed to start. With a second address som tries it at once; otherwise the server counts
  // as down for a while.
  void StreamFailed();
  // The app is back in front, perhaps on another network: the address is chosen afresh at the next lookup.
  void NetworkMayHaveChanged();
  // The PC joined or left a network. The addresses are asked again at once, so a song streaming from
  // one that is gone can move now.
  void NetworkChanged();
  // What a request to `url` has to carry besides the URL: the access token, for the away address only.
  Headers HeadersFor(const std::string& url) const;

  // The entry that is this catalog song, or null: the cleaned titles must agree, the entry's artists must
  // include the lead one, and the lengths be within `tolerance` seconds. Then the full title and the
  // album decide, then the order listed. With no length to compare, only a lone candidate counts.
  static const Entry* Pick(const std::vector<Entry>& entries, const Song& song, double tolerance = 3);
  static const Entry* Pick(const std::vector<const Entry*>& entries, const Song& song, double tolerance = 3);

  static std::string StreamUrl(const std::string& id, const Configuration& configuration, const Route* route = nullptr);
  // The same stream as a 320 kbps MP3, for a format this PC can't play. Empty unless `url` asked for the original.
  static std::string TranscodedStreamUrl(const std::string& url);
  using Query = std::vector<std::pair<std::string, std::string>>;
  static std::string Url(const std::string& endpoint, const std::string& apiKey, const Route& route, const Query& parameters = {});
  // What som asks a plain-http address before trusting it with the key: no key in it.
  static std::string IdentityUrl(const Route& route);
  static net::Request RequestFor(std::string url, const Route& route, double timeout = 0);
  static bool Belongs(const std::string& url, const Route& route); // same scheme, host and port, under its path
  // Plain http:// to anywhere that could be out on the internet, which must be https:// instead.
  static bool NeedsSecureConnection(const Address& address);

  enum class Probe { Answers, Silent, LocalNetworkDenied };
  struct RaceResult { int winner = -1; std::vector<std::optional<Probe>> results; };
  // Asks `count` addresses at once, in order of preference. The first that answers wins once every one
  // before it has failed; if a later one answers first, the earlier ones get `grace` seconds longer.
  static Task<RaceResult> Race(int count, double grace, std::function<Task<Probe>(int index, CancelToken cancel)> ask);

  struct ConnectionResult {
    enum class Kind {
      Connected, KeyRejected, Unreachable, LocalNetworkDenied, NoApiKeySupport,
      InsecureAddress, // plain http:// to an address on the internet
      AccessDenied,    // Cloudflare Access, or another gateway, turned the access token away
      Redirected, NotSubsonic, InvalidAddress, MissingKey, Failed,
    };
    Kind kind = Kind::Unreachable;
    std::string server, user, message; // server and user may be empty
    bool IsSuccess() const { return kind == Kind::Connected; }
    std::string Message() const;
    bool operator==(const ConnectionResult&) const = default;
  };
  // Says in plain words whether som can use one address. A plain-http one is first asked what it is,
  // without the key. The access token goes to an away address only.
  static Task<ConnectionResult> TestConnection(std::string address, std::string apiKey, Route::Kind kind,
                                               std::optional<AccessToken> access, Request request);
  Task<ConnectionResult> Test(std::string address, std::string apiKey, Route::Kind kind, std::optional<AccessToken> access = {}) const {
    return TestConnection(std::move(address), std::move(apiKey), kind, std::move(access), request_);
  }
  static Task<net::Response> FetchFromServer(net::Request request, CancelToken cancel);

private:
  struct Answer { Outcome outcome; Route route; };
  using Cached = std::optional<std::string>; // the entry's ID, or nothing: it isn't there
  static Task<Outcome> Call(net::Request request, Request send, CancelToken cancel = {});
  static Task<Probe> ProbeRoute(Route route, std::string apiKey, bool isOnlyRoute, Request send, CancelToken cancel);
  static ConnectionResult Classify(const Outcome& ping, const Outcome* extensions, bool usesAccess = false);
  // Calls `endpoint` at `route`; if that address has stopped answering, at the other one. Nothing when the
  // settings changed meanwhile, so the answer is to a question nobody asks now.
  Task<std::optional<Answer>> Ask(std::string endpoint, Query parameters, Configuration configuration, Route route);
  Resolution Resolved(const Cached& cached, const Configuration& configuration, const Route& route) const;
  Task<std::optional<Route>> ChooseRoute();
  Task<std::optional<Route>> RouteFailed(Route failed);
  Task<std::optional<Route>> FindRoute(std::optional<Route> excluding);
  void Use(const Route& found);
  void Pause();
  void Reset();

  Request request_;
  std::function<double()> now_;
  std::optional<Configuration> configuration_;
  int generation_ = 0;
  std::optional<Route> route_, lastRoute_;
  bool localNetworkDenied_ = false;
  std::unordered_map<int64_t, Cached> cache_; // by catalog song; the same at either address
  double pausedUntil_, routeChosenAt_;
  int settings_ = 0; // bumped by settings changes only: answers to questions asked under old ones are dropped
  int network_ = 0;  // bumped by network changes: an answer found on the one the PC has left isn't used
  std::optional<Task<std::optional<Route>>> probing_;
};

} // namespace som
