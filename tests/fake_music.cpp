#include "fake_music.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "json.h"

namespace fake {
namespace {

using som::json::Quote;

std::string Slurp(const std::string& path) {
  std::ifstream in(std::filesystem::path(reinterpret_cast<const char8_t*>(path.c_str())), std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

std::string Lower(std::string s) {
  for (char& c : s) if ((unsigned char)c < 0x80) c = (char)std::tolower((unsigned char)c);
  return s;
}

std::string Ok(const std::string& members) {
  return R"({"subsonic-response":{"status":"ok","version":"1.16.1","type":"navidrome","serverVersion":"0.65.0","openSubsonic":true)" +
         (members.empty() ? "" : "," + members) + "}}";
}
std::string Failed(int code, const std::string& message) {
  return R"({"subsonic-response":{"status":"failed","version":"1.16.1","error":{"code":)" + std::to_string(code) + ",\"message\":" + Quote(message) + "}}}";
}

std::string Entry(const MusicTrack& t) {
  std::string out = "{\"id\":" + Quote(t.id) + ",\"title\":" + Quote(t.title) + ",\"artist\":" + Quote(t.artist) + ",\"album\":" + Quote(t.album) +
                    ",\"duration\":" + std::to_string(t.seconds) + ",\"contentType\":" + Quote(t.type);
  if (!t.albumId.empty()) out += ",\"albumId\":" + Quote(t.albumId);
  if (!t.artistId.empty()) out += ",\"artistId\":" + Quote(t.artistId) + ",\"artists\":[{\"id\":" + Quote(t.artistId) + ",\"name\":" + Quote(t.artist) + "}]" +
                                  ",\"albumArtists\":[{\"id\":" + Quote(t.artistId) + ",\"name\":" + Quote(t.artist) + "}]";
  if (!t.cover.empty()) out += ",\"coverArt\":" + Quote(t.cover);
  if (!t.genre.empty()) out += ",\"genre\":" + Quote(t.genre);
  if (t.year) out += ",\"year\":" + std::to_string(t.year);
  if (t.track) out += ",\"track\":" + std::to_string(t.track) + ",\"discNumber\":1";
  return out + "}";
}

} // namespace

std::string AudioFile(const std::string& name) { return std::string(SOM_TEST_AUDIO) + "/" + name; }

std::string CoverPicture(const std::string& seed, int size) {
  size = std::clamp(size, 16, 1000);
  uint32_t hash = 2166136261u;
  for (unsigned char c : seed) hash = (hash ^ c) * 16777619u;
  const auto pick = [&](int shift) { return 40 + (int)(hash >> shift & 0xFF) * 200 / 255; };
  const uint32_t row = (uint32_t)(size * 3 + 3) & ~3u, bytes = 54 + row * (uint32_t)size;
  std::string out(bytes, '\0');
  const auto put = [&](size_t at, uint32_t v, int n) { for (int i = 0; i < n; ++i) out[at + i] = (char)(v >> (8 * i)); };
  out[0] = 'B'; out[1] = 'M';
  put(2, bytes, 4); put(10, 54, 4); put(14, 40, 4); put(18, (uint32_t)size, 4); put(22, (uint32_t)size, 4); put(26, 1, 2); put(28, 24, 2);
  for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
    const int down = y * 255 / size, across = x * 255 / size, dx = x - size / 2, dy = y - size / 2;
    const bool ring = dx * dx + dy * dy < size * size / 9 && dx * dx + dy * dy > size * size / 14;
    char* p = &out[54 + (size_t)(size - 1 - y) * row + (size_t)x * 3];
    for (int c = 0; c < 3; ++c) p[c] = (char)(ring ? 235 : (pick(8 * c) * (255 - down) + pick(8 * c + 5) * down) / 255 * (160 + across * 95 / 255) / 255);
  }
  return out;
}

std::vector<MusicTrack> Library() {
  struct Album { const char *title, *artist, *genre; int year; std::vector<const char*> songs; };
  static const std::vector<Album> albums = {
    {"Paper Lanterns", "The Tidewater Trio", "Jazz", 1964, {"Paper Lanterns", "Slow Ferry", "Track 2", "Track 10", "Track 1"}},
    {"Harbour Lights", "The Tidewater Trio", "Jazz", 1968, {"Harbour Lights", "Low Tide", "Salt & Smoke"}},
    {"Glass Highway", "Mara Quill", "Rock", 1977, {"Glass Highway", "Radio Silence", "Every Other Mile", "Fourteen Hours"}},
    {"Neon Orchard", "Kite Machine", "Electronic", 1985, {"Neon Orchard", "Night Bus", "Pulse Width", "Afterimage"}},
    {"Concrete Garden", "Dre Halloran", "Hip-Hop/Rap", 1996, {"Concrete Garden", "Corner Store", "Two Trains"}},
    {"Small Hours", "Anna Björk Ólafs", "Alternative", 2004, {"Small Hours", "Þögn", "Ísland", "Until the Snow (Remastered)"}},
    {"夜の海", "青い灯台", "J-Pop", 2013, {"夜の海", "終電", "ひまわりの丘", "カセットテープ"}},
    {"Северный ветер", "Полярная ночь", "Alternative", 2016, {"Северный ветер", "Тихий двор", "Белые крыши"}},
    {"밤의 도시", "하늘소리", "K-Pop", 2019, {"밤의 도시", "우산", "첫차"}},
    {"ليل طويل", "نور الشام", "World", 2021, {"ليل طويل", "على الطريق"}},
    {"Everything After", "Mara Quill", "Rock", 2022, {"Everything After", "Hold the Line Open (feat. Kite Machine)", "A Very Long Title That Goes On and On Until It Has to Be Cut Short Somewhere Sensible", "Homing"}},
    {"Soft Machines", "Kite Machine", "Electronic", 2024, {"Soft Machines", "Idle Loop", "Warm Boot", "Ghost Note"}},
  };
  std::vector<MusicTrack> out;
  int album = 0;
  for (const Album& a : albums) {
    ++album;
    int number = 0;
    for (const char* title : a.songs) {
      MusicTrack t;
      t.id = "song-" + std::to_string(album) + "-" + std::to_string(++number);
      t.title = title;
      t.artist = a.artist;
      t.album = a.title;
      t.albumId = "album-" + std::to_string(album);
      t.artistId = std::string("artist-") + a.artist;
      t.genre = a.genre;
      t.cover = "cover-" + std::to_string(album);
      t.year = a.year;
      t.track = number;
      out.push_back(std::move(t));
    }
  }
  return out;
}

MusicServer::MusicServer(std::vector<MusicTrack> tracks, int port) : tracks_(std::move(tracks)), transcoded(AudioFile("ramp-cbr.mp3")) {
  http_ = std::make_unique<HttpServer>([this](const HttpRequest& request, HttpReply& reply) { Handle(request, reply); }, port);
}

std::vector<HttpRequest> MusicServer::Streams() const {
  auto all = Requests();
  std::erase_if(all, [](const HttpRequest& r) { return r.path != "/rest/stream"; });
  return all;
}

void MusicServer::Handle(const HttpRequest& request, HttpReply& reply) {
  const auto query = [&](const char* name) { const auto it = request.query.find(name); return it == request.query.end() ? std::string() : it->second; };
  const auto json = [&](const std::string& body) { reply.Full(200, "application/json", body); };
  if (redirect) { reply.Full(302, "text/html", "", {{"Location", "http://127.0.0.1:9/elsewhere"}}); return; }
  if (!accessId.empty() && (request.Header("cf-access-client-id") != accessId || request.Header("cf-access-client-secret") != accessSecret)) {
    reply.Full(403, "text/html", "<html>Forbidden</html>");
    return;
  }
  if (!request.path.starts_with("/rest/")) { reply.Full(404, "text/html", "<html>Not here</html>"); return; }
  const std::string endpoint = request.path.substr(6);
  if (endpoint == "getOpenSubsonicExtensions") return json(Ok(R"("openSubsonicExtensions":[{"name":"apiKeyAuthentication","versions":[1]},{"name":"formPost","versions":[1]}])"));
  if (rejectKey || query("apiKey") != key) return json(Failed(44, "Invalid API key"));
  if (endpoint == "ping") return json(Ok(""));
  if (endpoint == "tokenInfo") return json(Ok(R"("tokenInfo":{"username":"listener"})"));
  if (endpoint == "getScanStatus") return json(Ok(R"("scanStatus":{"scanning":false,"count":)" + std::to_string(tracks_.size()) + R"(,"lastScan":"2026-12-20T10:00:00Z"})"));
  if (endpoint == "getCoverArt") {
    const std::string id = query("id");
    if (id.empty() || id == "missing") return json(Failed(70, "Artwork not found"));
    reply.Full(200, "image/bmp", CoverPicture(id, query("size").empty() ? 600 : std::stoi(query("size"))));
    return;
  }
  if (endpoint == "search3") {
    const size_t offset = query("songOffset").empty() ? 0 : std::stoul(query("songOffset")), count = query("songCount").empty() ? 20 : std::stoul(query("songCount"));
    const std::string words = Lower(query("query"));
    std::string songs;
    size_t at = 0, taken = 0;
    for (const MusicTrack& t : tracks_) {
      const std::string all = Lower(t.title + " " + t.artist + " " + t.album);
      bool every = true;
      if (words != "\"\"") for (size_t i = 0; i < words.size();) {
        const size_t end = std::min(words.find(' ', i), words.size());
        every = every && all.find(words.substr(i, end - i)) != std::string::npos;
        i = end + 1;
      }
      if (!every || at++ < offset || taken >= count) continue;
      songs += (taken++ ? "," : "") + Entry(t);
    }
    return json(Ok("\"searchResult3\":{\"song\":[" + songs + "]}"));
  }
  if (endpoint == "stream") return Stream(request, reply);
  json(Failed(0, "Unknown"));
}

void MusicServer::Stream(const HttpRequest& request, HttpReply& reply) {
  const auto query = [&](const char* name) { const auto it = request.query.find(name); return it == request.query.end() ? std::string() : it->second; };
  if (delay > 0) reply.Wait(delay);
  if (streamStatus) { reply.Full(streamStatus, "text/html", "<html>Something else</html>"); return; }
  const auto track = std::find_if(tracks_.begin(), tracks_.end(), [&](const MusicTrack& t) { return t.id == query("id"); });
  if (track == tracks_.end()) { reply.Full(200, "application/json", Failed(70, "Song not found")); return; }
  const bool converting = query("format") == "mp3";
  if (converting && transcoded.empty()) { reply.Full(200, "application/json", Failed(0, "No transcoding")); return; }
  const std::string sound = Slurp(converting ? transcoded : track->file);
  const std::string type = converting ? "audio/mpeg" : track->type;
  size_t from = 0;
  if (converting) {
    // As Navidrome: no ranges while it converts, and a length it works out from the bitrate.
    std::vector<std::pair<std::string, std::string>> headers = {{"Content-Type", type}, {"Accept-Ranges", "none"}};
    reply.Head(200, headers, hideLength ? -1 : (long long)sound.size() * 103 / 100);
  } else if (ignoreRanges) {
    reply.Head(200, {{"Content-Type", type}}, hideLength ? -1 : (long long)sound.size());
  } else if (const std::string range = request.Header("range"); range.starts_with("bytes=")) {
    from = std::stoul(range.substr(6));
    if (from >= sound.size()) { reply.Full(416, "", "", {{"Content-Range", "bytes */" + std::to_string(sound.size())}}); return; }
    size_t last = sound.size() - 1;
    if (const size_t dash = range.find('-'); dash + 1 < range.size()) last = std::min<size_t>(last, std::stoul(range.substr(dash + 1)));
    reply.Head(206, {{"Content-Type", type}, {"Accept-Ranges", "bytes"},
                     {"Content-Range", "bytes " + std::to_string(from) + "-" + std::to_string(last) + "/" + std::to_string(sound.size())}}, (long long)(last - from + 1));
  } else {
    reply.Head(200, {{"Content-Type", type}, {"Accept-Ranges", "bytes"}}, (long long)sound.size());
  }
  size_t sent = 0;
  const size_t step = bytesPerSecond > 0 ? std::max<size_t>(1, bytesPerSecond / 20) : 16 * 1024;
  while (from < sound.size()) {
    if (stallAfter >= 0 && (long long)sent >= stallAfter) { reply.Wait(60); return; }
    if (dropAfter >= 0 && (long long)sent >= dropAfter) { dropAfter = -1; reply.Finish(); return; }
    size_t n = std::min(step, sound.size() - from);
    if (stallAfter >= 0) n = std::min<size_t>(n, (size_t)(stallAfter - (long long)sent));
    if (dropAfter >= 0) n = std::min<size_t>(n, (size_t)std::max<long long>(0, dropAfter - (long long)sent));
    if (n && !reply.Send(sound.substr(from, n))) return;
    from += n;
    sent += n;
    if (bytesPerSecond > 0) reply.Wait(0.05);
  }
  if (converting) reply.End(); // the guess was too long: the connection just ends
}

} // namespace fake
