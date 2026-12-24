// som_fake_server: a music server and an account service on this PC, for trying som out by hand without
// touching a real one. Nothing leaves the PC and nothing here is a real key or password.
//
//   som_fake_server [--profile <folder>] [--songs <file>] [--sound <file>] [--port 4533]
//                   [--slow <bytes per second>] [--stall <bytes>] [--drop <bytes>] [--ignore-ranges]
//                   [--redirect] [--reject-key]
//
// --profile sets up a som profile that uses it: start som with SOM_PROFILE_DIR=<folder> and
// SOM_FAKE_ACCOUNT_PORT=<port + 1>. Any email signs in there with any password but "wrong-password", and
// the invite code SMTRY222 creates an account. --songs adds
// songs, one a line: title, artist, album, seconds, year and genre, separated by tabs. --sound is what
// they all sound like (a quiet tone is kindest).
#include <winsock2.h>
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "fake_account.h"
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

  std::vector<fake::MusicTrack> tracks = fake::Library();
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

  fake::AccountServer account(port + 1);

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
