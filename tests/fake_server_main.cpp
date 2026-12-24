// som_fake_server: a music server and an account service on this PC, for trying som out by hand without
// touching a real one. Nothing leaves the PC and nothing here is a real key or password.
//
//   som_fake_server [--profile <folder>] [--songs <file>] [--sound <file>] [--port 4533]
//                   [--slow <bytes per second>] [--stall <bytes>] [--drop <bytes>] [--ignore-ranges]
//                   [--redirect] [--reject-key]
//
// --profile sets up a som profile that uses it: start som with SOM_PROFILE_DIR=<folder>. --songs adds
// songs, one a line: title, artist, album, seconds, year and genre, separated by tabs. --sound is what
// they all sound like (a quiet tone is kindest).
#include <winsock2.h>
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "fake_music.h"
#include "files.h"
#include "json.h"
#include "secrets.h"
#include "settings.h"
#include "util.h"

namespace {

std::vector<std::string> Split(const std::string& line, char by) {
  std::vector<std::string> out;
  std::istringstream in(line);
  for (std::string part; std::getline(in, part, by);) out.push_back(part);
  return out;
}

// A made-up library: several artists, albums from every decade since the sixties, and the scripts a
// real one has.
std::vector<fake::MusicTrack> Library() {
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
  std::vector<fake::MusicTrack> out;
  int album = 0;
  for (const Album& a : albums) {
    ++album;
    int number = 0;
    for (const char* title : a.songs) {
      fake::MusicTrack t;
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

} // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  std::string profile, songs, sound = fake::AudioFile("ramp.flac");
  int port = 4533, seconds = 12;
  const auto option = [&](const char* name) -> const char* {
    for (int i = 1; i + 1 < argc; ++i) if (!strcmp(argv[i], name)) return argv[i + 1];
    return nullptr;
  };
  const auto flag = [&](const char* name) { for (int i = 1; i < argc; ++i) if (!strcmp(argv[i], name)) return true; return false; };
  if (const char* v = option("--profile")) profile = v;
  if (const char* v = option("--songs")) songs = v;
  if (const char* v = option("--sound")) sound = v;
  if (const char* v = option("--port")) port = atoi(v);
  if (const char* v = option("--seconds")) seconds = atoi(v);

  std::vector<fake::MusicTrack> tracks = Library();
  if (!songs.empty()) {
    std::ifstream in{std::filesystem::path(som::Widen(songs))};
    int number = 0;
    for (std::string line; std::getline(in, line);) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const auto part = Split(line, '\t');
      if (part.size() < 3) continue;
      fake::MusicTrack t;
      t.id = "extra-" + std::to_string(++number);
      t.title = part[0];
      t.artist = part[1];
      t.album = part[2];
      t.albumId = "extra-album-" + part[2] + part[1];
      t.artistId = "artist-" + part[1];
      t.cover = "cover-" + part[2];
      t.seconds = part.size() > 3 ? atoi(part[3].c_str()) : seconds;
      t.year = part.size() > 4 ? atoi(part[4].c_str()) : 0;
      if (part.size() > 5) t.genre = part[5];
      tracks.push_back(std::move(t));
    }
  }
  const std::string ending = std::filesystem::path(som::Widen(sound)).extension().string();
  for (auto& t : tracks) {
    t.file = sound;
    t.type = ending == ".flac" ? "audio/flac" : ending == ".mp3" ? "audio/mpeg" : ending == ".opus" ? "audio/ogg" : "audio/mp4";
    if (songs.empty() || !t.id.starts_with("extra-")) t.seconds = seconds;
  }

  fake::MusicServer server(tracks, port);
  server.key = "fake-key-for-trying-som";
  if (const char* v = option("--slow")) server.bytesPerSecond = atoi(v);
  if (const char* v = option("--stall")) server.stallAfter = atoll(v);
  if (const char* v = option("--drop")) server.dropAfter = atoll(v);
  server.ignoreRanges = flag("--ignore-ranges");
  server.redirect = flag("--redirect");
  server.rejectKey = flag("--reject-key");

  fake::HttpServer account([](const fake::HttpRequest& request, fake::HttpReply& reply) {
    if (request.path == "/auth/v1/token") reply.Full(200, "application/json", R"({"access_token":"fake","refresh_token":"fake","expires_in":3600})");
    else reply.Full(404, "application/json", "{}");
  }, port + 1);

  if (!profile.empty()) {
    som::files::SetProfile(std::filesystem::absolute(som::Widen(profile)).wstring());
    som::Settings settings = som::LoadSettings();
    settings.libraryServer = "http://127.0.0.1:" + std::to_string(port);
    settings.volume = 0.05f;
    som::SaveSettings(settings);
    som::secrets::Set(som::secrets::kLibraryApiKey, server.key);
  }
  printf("Music server: %s (%zu songs)\nAccount service: %s\nCtrl+C stops them.\n", server.Url().c_str(), tracks.size(), account.Url().c_str());
  fflush(stdout);
  Sleep(INFINITE);
}
