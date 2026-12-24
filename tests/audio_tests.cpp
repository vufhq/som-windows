#include "test.h"
#include <cmath>
#include <chrono>
#include <thread>
#include "audio_track.h"
#include "fake_music.h"
#include "files.h"
#include "song_stream.h"
#include "util.h"

// The songs in tests/audio grow louder in step with the time, from silence to full volume over 12
// seconds, with noise in the second half that makes it take far more of the file. How loud the sound is
// tells where in the song it really comes from, whatever a decoder claims. Made with, for each format:
//   ffmpeg -f lavfi -i "aevalsrc=exprs='(t/12)*sin(2*PI*441*t)+0.03*(random(0)-0.5)*gt(t\,6)':s=22050:d=12" …

using namespace som;
using S = std::string;
using Got = AudioTrack::Got;
using Status = SongStream::Status;

namespace {

std::vector<fake::MusicTrack> Songs() {
  const auto song = [](const S& id, const S& file, const S& type) { fake::MusicTrack t; t.id = id; t.title = id; t.artist = "Tester"; t.file = fake::AudioFile(file); t.type = type; return t; };
  return {song("flac", "ramp.flac", "audio/flac"), song("cbr", "ramp-cbr.mp3", "audio/mpeg"), song("vbr", "ramp-vbr.mp3", "audio/mpeg"),
          song("m4a", "ramp.m4a", "audio/mp4"), song("alac", "ramp-alac.m4a", "audio/mp4"), song("opus", "ramp.opus", "audio/ogg")};
}

// Where the sound really is, by how loud it is around `at` seconds after the start of `chunk`.
// `gain`: LAME turns a low bitrate down by 5%.
constexpr double kCbrGain = 0.947;
double Heard(const std::vector<float>& samples, const AudioFormat& f, double skip = 0, double gain = 1) {
  const size_t from = (size_t)(skip * f.rate) * f.channels, n = std::min(samples.size(), from + (size_t)(f.rate / 21) * f.channels);
  double sum = 0;
  for (size_t i = from; i < n; ++i) sum += (double)samples[i] * samples[i];
  return n > from ? std::sqrt(sum / (double)(n - from) * 2) / gain * 12 - 0.0226 : -1;
}

// At least `seconds` of sound from here; its first moment in `time`.
bool Take(AudioTrack& track, double seconds, std::vector<float>& out, AudioFormat& format, double& time) {
  out.clear();
  for (bool first = true;; first = false) {
    AudioChunk chunk;
    if (track.Read(chunk) != Got::Chunk) return false;
    if (first) { time = chunk.time; format = chunk.format; }
    out.insert(out.end(), chunk.samples.begin(), chunk.samples.end());
    if ((double)out.size() / format.channels / format.rate >= seconds) return true;
  }
}

double PlayOut(AudioTrack& track) { // the time it ends at
  double end = -1;
  AudioChunk chunk;
  Got got;
  while ((got = track.Read(chunk)) == Got::Chunk) end = chunk.time + chunk.Seconds();
  return got == Got::End ? end : -1;
}

std::unique_ptr<AudioTrack> OpenTrack(const S& url, std::shared_ptr<SongStream>* keep = nullptr) {
  auto stream = SongStream::Open(url, {});
  if (keep) *keep = stream;
  return AudioTrack::Open(stream);
}

void SkipsAreExact(const S& id, double tolerance, double gain = 1) {
  fake::MusicServer server(Songs());
  const auto track = OpenTrack(server.StreamUrl(id));
  REQUIRE(track);
  if (std::fabs(track->Duration() - 12) > 0.08) test::Fail(__FILE__, __LINE__, id + " claims to last " + std::to_string(track->Duration()));
  for (const double to : {0.0, 9.0, 3.0, 7.5, 11.2, 1.0}) {
    if (to > 0) CHECK(track->Seek(to));
    std::vector<float> samples;
    AudioFormat format;
    double time = -1;
    REQUIRE(Take(*track, 0.2, samples, format, time));
    const double heard = Heard(samples, format, 0.08, gain) - 0.08;
    if (std::fabs(time - to) > 0.03 || std::fabs(heard - to) > tolerance)
      test::Fail(__FILE__, __LINE__, id + ": skipped to " + std::to_string(to) + ", says " + std::to_string(time) + ", plays " + std::to_string(heard));
  }
  CHECK(std::fabs(PlayOut(*track) - 12) < 0.1);
  CHECK(track->Seek(5)); // still works after the end
  AudioChunk chunk;
  CHECK(track->Read(chunk) == Got::Chunk);
  CHECK(track->Seek(500));
  CHECK(track->Read(chunk) == Got::End);
}

} // namespace

// Windows' own reader is three seconds out here, which is why som finds the place itself.
TEST(audio, FlacSkipsLandWhereTheySay) { SkipsAreExact("flac", 0.12); }
TEST(audio, ConstantMp3SkipsLandWhereTheySay) { SkipsAreExact("cbr", 0.15, kCbrGain); }
TEST(audio, VariableMp3SkipsLandWhereTheySay) { SkipsAreExact("vbr", 0.15); }
TEST(audio, AacSkipsLandWhereTheySay) { SkipsAreExact("m4a", 0.15); }
TEST(audio, AlacSkipsLandWhereTheySay) { SkipsAreExact("alac", 0.12); }

TEST(audio, FlacHeadersAreCheckedNotGuessed) {
  fake::MusicServer server(Songs());
  const auto stream = SongStream::Open(server.StreamUrl("flac"), {});
  const auto index = FlacIndex::Open(*stream, 0);
  REQUIRE(index);
  CHECK(std::fabs(index->Duration() - 12) < 0.001);
  for (const double to : {0.0, 2.0, 5.9, 6.1, 11.9}) {
    const auto place = index->Find(*stream, to);
    REQUIRE(place);
    CHECK(place->time <= to);
    char head[16];
    size_t got = 0;
    CHECK(stream->Read(place->at, head, sizeof head, &got) == Status::Ok && got == sizeof head);
    const auto frame = index->ParseFrame(reinterpret_cast<const uint8_t*>(head), sizeof head);
    REQUIRE(frame);
    CHECK(std::fabs((double)frame->sample / 22050 - place->time) < 0.0001);
    head[3] ^= 0x10; // damaged: its checksum no longer fits
    CHECK(!index->ParseFrame(reinterpret_cast<const uint8_t*>(head), sizeof head));
  }
}

TEST(audio, AConversionPlaysBeforeItHasFinished) {
  // Eight times the song, a minute and a half, sent so slowly that all of it would take eight seconds.
  fake::MusicServer server(Songs());
  const std::string once = files::Read(Widen(fake::AudioFile("ramp-cbr.mp3"))).value_or("");
  std::string eight;
  for (int i = 0; i < 8; ++i) eight += once;
  const std::wstring file = files::Local() + L"\\eight.mp3";
  REQUIRE(files::Write(file, eight));
  server.transcoded = Narrow(file);
  server.bytesPerSecond = 100'000;
  std::shared_ptr<SongStream> stream;
  const auto converted = OpenTrack(server.Url("/rest/stream?id=opus&apiKey=test-key&format=mp3&maxBitRate=320&estimateContentLength=true"), &stream);
  REQUIRE(converted);
  AudioChunk chunk;
  CHECK(converted->Read(chunk) == Got::Chunk);
  CHECK(stream->Held().second < eight.size() / 2);
}

TEST(audio, AConversionPlaysToItsRealEnd) {
  // The way Navidrome converts: no ranges, a length it only guesses, and slower than a file.
  fake::MusicServer server(Songs());
  server.bytesPerSecond = 200'000;
  std::shared_ptr<SongStream> stream;
  const S mp3 = server.Url("/rest/stream?id=opus&apiKey=test-key&format=mp3&maxBitRate=320&estimateContentLength=true");
  const auto converted = OpenTrack(mp3, &stream);
  REQUIRE(converted);
  AudioChunk chunk;
  CHECK(converted->Read(chunk) == Got::Chunk);
  CHECK(!stream->Ranged());
  CHECK(std::fabs(converted->Duration() - 12) < 0.5);
  CHECK(converted->Seek(6));
  std::vector<float> samples;
  AudioFormat format;
  double time = 0;
  REQUIRE(Take(*converted, 0.2, samples, format, time));
  CHECK(std::fabs(time - 6) < 0.03 && std::fabs(Heard(samples, format, 0.08, kCbrGain) - 0.08 - 6) < 0.15);
  CHECK(std::fabs(PlayOut(*converted) - 12) < 0.15); // it ends where the sound does
}

TEST(audio, AServerThatIgnoresRangesStillPlaysAndSkips) {
  for (const bool hidden : {false, true}) {
    fake::MusicServer server(Songs());
    server.ignoreRanges = true;
    server.hideLength = hidden;
    const auto track = OpenTrack(server.StreamUrl(hidden ? "cbr" : "flac"));
    REQUIRE(track);
    for (const double to : {8.0, 2.0}) {
      CHECK(track->Seek(to));
      std::vector<float> samples;
      AudioFormat format;
      double time = 0;
      REQUIRE(Take(*track, 0.2, samples, format, time));
      CHECK(std::fabs(time - to) < 0.03 && std::fabs(Heard(samples, format, 0.08, hidden ? kCbrGain : 1) - 0.08 - to) < 0.15);
    }
    CHECK(std::fabs(PlayOut(*track) - 12) < 0.15);
  }
}

TEST(audio, WhatWindowsCannotPlayIsTheFilesFault) {
  fake::MusicServer server(Songs());
  std::shared_ptr<SongStream> stream;
  CHECK(!OpenTrack(server.StreamUrl("opus"), &stream) && !stream->ServerFailed());
  CHECK(!OpenTrack(server.StreamUrl("no such song"), &stream) && !stream->ServerFailed()); // an error written as text
  // A refusal is the server's.
  for (const int status : {401, 403, 404, 500, 302}) {
    server.streamStatus = status;
    CHECK(!OpenTrack(server.StreamUrl("flac"), &stream) && stream->ServerFailed());
  }
  server.Stop();
  CHECK(!OpenTrack(server.StreamUrl("flac"), &stream) && stream->ServerFailed());
}

TEST(audio, OnlyPiecesAreAskedForAndHeadersGoAlong) {
  fake::MusicServer server(Songs());
  server.accessId = "id.access";
  server.accessSecret = "s3cret";
  const auto stream = SongStream::Open(server.StreamUrl("flac"), {{"CF-Access-Client-Id", "id.access"}, {"CF-Access-Client-Secret", "s3cret"}});
  char bytes[8];
  size_t got = 0;
  CHECK(stream->Read(200'000, bytes, 8, &got) == Status::Ok && got == 8);
  CHECK(stream->Ranged() && stream->Type() == "audio/flac" && stream->Length() == 242'105);
  CHECK(stream->Read(242'100, bytes, 8, &got) == Status::Ok && got == 5); // short at the end
  CHECK(stream->Read(300'000, bytes, 8, &got) == Status::Ok && got == 0);
  for (const auto& r : server.Streams()) CHECK(r.Header("range").starts_with("bytes=") && r.Header("cf-access-client-secret") == "s3cret");
  // Without them it's refused.
  const auto refused = SongStream::Open(server.StreamUrl("flac"), {});
  CHECK(refused->Read(0, bytes, 8, &got) == Status::Failed && refused->ServerFailed());
}

TEST(audio, ALostConnectionIsPickedUpWhereItStopped) {
  fake::MusicServer server(Songs());
  server.dropAfter = 100'000;
  const auto stream = SongStream::Open(server.StreamUrl("flac"), {});
  std::string whole(242'105, '\0');
  size_t got = 0;
  CHECK(stream->Read(0, whole.data(), whole.size(), &got) == Status::Ok && got == whole.size());
  const auto asked = server.Streams();
  REQUIRE(asked.size() == 2);
  CHECK(asked[1].Header("range") != "bytes=0-");
  CHECK(whole.compare(0, 4, "fLaC") == 0);
}

TEST(audio, SkippingDoesntWaitForAServerThatWentQuiet) {
  fake::MusicServer server(Songs());
  server.stallAfter = 50'000;
  const auto stream = SongStream::Open(server.StreamUrl("flac"), {});
  char bytes[8];
  size_t got = 0;
  CHECK(stream->Read(0, bytes, 8, &got) == Status::Ok);
  std::thread skip([&] { std::this_thread::sleep_for(std::chrono::milliseconds(150)); stream->Interrupt(); });
  CHECK(stream->Read(60'000, bytes, 8, &got) == Status::Interrupted);
  skip.join();
  CHECK(stream->Read(8, bytes, 8, &got) == Status::Ok); // what is here is still served
  server.stallAfter = -1;
  stream->Continue();
  CHECK(stream->Read(200'000, bytes, 8, &got) == Status::Ok && got == 8); // over a new connection
  stream->Close();
  CHECK(stream->Read(0, bytes, 8, &got) == Status::Interrupted);
}
