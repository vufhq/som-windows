#include "test.h"
#include <cmath>
#include "audio_host.h"
#include "fake_music.h"
#include "fake_speakers.h"
#include "json.h"
#include "music_server.h"

// The whole way from a command to sound: a server on this PC, Windows' decoders, and speakers that
// listen instead of playing. The songs' loudness tells the time (see audio_tests.cpp).

using namespace som;
using S = std::string;

namespace {

fake::MusicTrack Song(const S& id, const S& file, const S& type) { fake::MusicTrack t; t.id = id; t.title = id; t.file = fake::AudioFile(file); t.type = type; return t; }

struct Rig {
  fake::MusicServer server{{Song("flac", "ramp.flac", "audio/flac"), Song("cbr", "ramp-cbr.mp3", "audio/mpeg"), Song("m4a", "ramp.m4a", "audio/mp4"), Song("opus", "ramp.opus", "audio/ogg")}};
  std::shared_ptr<fake::Heard> heard = std::make_shared<fake::Heard>();
  std::unique_ptr<AudioHost> host;
  std::vector<json::Value> events;

  explicit Rig(double speed = 8, AudioHost::Timeouts timeouts = {}) {
    heard->speed = speed;
    host = std::make_unique<AudioHost>(fake::MakeSpeakers(heard), timeouts);
    host->Attach([this](const S& text) { events.push_back(json::Value::Parse(text)); });
    CHECK(events.empty()); // `ready` comes once Player has finished wiring itself up
    CHECK(test::Until([&] { return !events.empty() && events[0]["ev"].Str() == "ready"; }, 2));
    host->Send(R"({"cmd":"init","volume":1,"muted":false})");
  }
  void Load(const S& id, bool autoplay = true, double at = 0) {
    host->Send("{\"cmd\":\"load\",\"url\":" + json::Quote(server.StreamUrl(id)) + ",\"autoplay\":" + (autoplay ? "true" : "false") +
               (at > 0 ? ",\"t\":" + std::to_string(at) : "") + "}");
  }
  std::vector<S> States() const { std::vector<S> out; for (const auto& e : events) if (e["ev"].Str() == "state") out.push_back(e["state"].Str()); return out; }
  bool State(const S& state, double seconds = 20) { return test::Until([&] { const auto s = States(); return !s.empty() && s.back() == state; }, seconds); }
  const json::Value* Error() const { for (const auto& e : events) if (e["ev"].Str() == "error") return &e; return nullptr; }
  double Time() const { double t = -1; for (const auto& e : events) if (e["ev"].Str() == "time") t = e["t"].Num(); return t; }
  double Duration() const { double d = -1; for (const auto& e : events) if (e["ev"].Str() == "time") d = e["d"].Num(); return d; }
  // Where in the song the last thing played came from.
  double Playing() {
    const auto last = heard->Last((size_t)(heard->format.rate / 21));
    double sum = 0;
    for (const float v : last) sum += (double)v * v;
    return last.empty() ? -1 : std::sqrt(sum / (double)last.size() * 2) * 12;
  }
};

} // namespace

TEST(audio_host, ASongPlaysFromStartToEnd) {
  Rig rig(12);
  rig.Load("flac");
  CHECK_EQ(rig.States(), (std::vector<S>{"buffering"})); // at once, before anything has arrived
  CHECK(rig.State("playing"));
  CHECK(std::fabs(rig.Duration() - 12) < 0.1);
  CHECK(rig.State("ended"));
  CHECK_EQ(rig.States(), (std::vector<S>{"buffering", "playing", "ended"}));
  CHECK(!rig.Error());
  CHECK(std::abs((long long)rig.heard->Count() - 12 * 22050) < 2500); // all of it, once
  // Playing it again starts over.
  rig.host->Send(R"({"cmd":"play"})");
  CHECK(rig.State("playing"));
  CHECK(test::Until([&] { return rig.heard->Count() > 13 * 22050; }, 3));
  CHECK(rig.Playing() < 3);
}

TEST(audio_host, LoadingWithoutAutoplayWaitsForPlay) {
  Rig rig;
  rig.Load("m4a", false);
  CHECK(rig.State("paused"));
  CHECK(test::Until([&] { return rig.Duration() > 0; }, 3));
  CHECK_EQ(rig.heard->Count(), size_t(0));
  rig.host->Send(R"({"cmd":"play"})");
  CHECK(rig.State("playing"));
  rig.host->Send(R"({"cmd":"pause"})");
  CHECK_EQ(rig.States().back(), S("paused"));
  test::Wait(async::Sleep(0.05));
  const size_t count = rig.heard->Count();
  const double time = rig.Time();
  test::Wait(async::Sleep(0.15));
  CHECK_EQ(rig.heard->Count(), count);
  CHECK_EQ(rig.Time(), time);
}

TEST(audio_host, StartingPartwayInAndSkippingPlayTheRightPart) {
  Rig rig(1);
  rig.Load("flac", true, 9);
  CHECK_EQ(rig.Time(), 9.0);
  CHECK(rig.State("playing"));
  test::Wait(async::Sleep(0.2));
  CHECK(std::fabs(rig.Playing() - 9.2) < 0.4);
  rig.host->Send(R"({"cmd":"seek","t":3})");
  CHECK_EQ(rig.Time(), 3.0);
  test::Wait(async::Sleep(0.3));
  CHECK(std::fabs(rig.Playing() - 3.3) < 0.4);
  CHECK(rig.State("playing"));
  test::Wait(async::Sleep(0.3));
  CHECK(rig.Time() > 3.2 && rig.Time() < 4);
}

TEST(audio_host, VolumeAndMuteAreHeardAndReported) {
  Rig rig(1);
  rig.Load("flac", true, 6);
  CHECK(rig.State("playing"));
  test::Wait(async::Sleep(0.15));
  const double full = rig.Playing();
  rig.host->Send(R"({"cmd":"volume","v":0.5})");
  CHECK(std::fabs(rig.events.back()["volume"].Num() - 0.5) < 0.001);
  test::Wait(async::Sleep(0.2));
  CHECK(std::fabs(rig.Playing() / full - 0.5) < 0.1);
  rig.host->Send(R"({"cmd":"mute","on":true})");
  CHECK(rig.events.back()["muted"].Bool());
  test::Wait(async::Sleep(0.2));
  CHECK(rig.Playing() < 0.01);
}

TEST(audio_host, WhatWindowsCannotDecodeIsTriedOnceAsAnMp3) {
  Rig rig;
  rig.Load("opus");
  CHECK(rig.State("playing"));
  const auto streams = rig.server.Streams();
  REQUIRE(streams.size() >= 2);
  CHECK(streams[0].query.at("format") == "raw");
  CHECK(streams.back().query.at("format") == "mp3" && streams.back().query.at("maxBitRate") == "320");
  CHECK(!rig.Error());
}

TEST(audio_host, AFileThatWontPlayEitherWayFails) {
  Rig rig;
  rig.server.transcoded.clear();
  rig.Load("opus");
  CHECK(test::Until([&] { return rig.Error(); }, 5));
  CHECK_EQ((*rig.Error())["code"].Str(), S("library_failed"));
  CHECK_EQ(rig.server.Streams().back().query.at("format"), S("mp3"));
}

TEST(audio_host, ARefusalIsTheServersFaultAndIsNotRetried) {
  Rig rig;
  rig.server.streamStatus = 403;
  rig.Load("flac");
  CHECK(test::Until([&] { return rig.Error(); }, 5));
  CHECK_EQ((*rig.Error())["code"].Str(), S("library_unreachable"));
  CHECK_EQ(rig.server.Streams().size(), size_t(1));
}

TEST(audio_host, ARedirectIsNeverFollowed) {
  Rig rig;
  rig.server.redirect = true;
  rig.Load("flac");
  CHECK(test::Until([&] { return rig.Error(); }, 5));
  CHECK_EQ((*rig.Error())["code"].Str(), S("library_unreachable"));
}

TEST(audio_host, ASlowStartCountsAsUnreachable) {
  Rig rig(8, {0.4, 10});
  rig.server.delay = 5;
  rig.Load("flac", true, 4);
  const double start = async::Now();
  CHECK(test::Until([&] { return rig.Error(); }, 3));
  CHECK(async::Now() - start > 0.35 && async::Now() - start < 1.5);
  CHECK_EQ((*rig.Error())["code"].Str(), S("library_unreachable"));
  CHECK_EQ((*rig.Error())["t"].Num(), 4.0); // nothing was heard: from where it was asked to start
}

TEST(audio_host, AStallIsReportedWithHowFarItGot) {
  Rig rig(4, {6, 0.5});
  rig.server.stallAfter = 180'000; // three quarters of the file
  rig.Load("flac");
  CHECK(rig.State("playing"));
  CHECK(rig.State("buffering"));
  CHECK(!rig.Error()); // not yet
  CHECK(test::Until([&] { return rig.Error(); }, 3));
  CHECK_EQ((*rig.Error())["code"].Str(), S("library_unreachable"));
  const double reached = (*rig.Error())["t"].Num();
  CHECK(reached > 6 && reached < 11);
}

TEST(audio_host, PausingDuringAStallCallsItOff) {
  Rig rig(4, {6, 0.4});
  rig.server.stallAfter = 120'000;
  rig.Load("flac");
  CHECK(rig.State("playing"));
  CHECK(rig.State("buffering"));
  rig.host->Send(R"({"cmd":"pause"})");
  test::Wait(async::Sleep(0.6));
  CHECK(!rig.Error());
  CHECK_EQ(rig.States().back(), S("paused"));
}

TEST(audio_host, ACutConnectionIsPickedUpWithoutAGap) {
  Rig rig(8);
  rig.server.dropAfter = 100'000;
  rig.Load("flac");
  CHECK(rig.State("ended"));
  CHECK(!rig.Error());
  CHECK(std::abs((long long)rig.heard->Count() - 12 * 22050) < 2500);
}

TEST(audio_host, HeadersComeFromTheMusicServerSettings) {
  Rig rig;
  rig.server.accessId = "id.access";
  rig.server.accessSecret = "s3cret";
  S asked;
  rig.host->headers = [&](const S& url) { asked = url; return net::Headers{{"CF-Access-Client-Id", "id.access"}, {"CF-Access-Client-Secret", "s3cret"}}; };
  rig.Load("flac");
  CHECK(rig.State("playing"));
  CHECK_EQ(asked, rig.server.StreamUrl("flac"));
}

TEST(audio_host, UnpluggingMovesToTheNextDeviceAndNoneIsExplained) {
  Rig rig(1);
  rig.Load("flac", true, 2);
  CHECK(rig.State("playing"));
  rig.heard->pulled = true;
  CHECK(test::Until([&] { return rig.heard->opened == 2; }, 2));
  CHECK(rig.State("playing"));
  CHECK(!rig.Error());
  rig.heard->none = true;
  rig.heard->pulled = true;
  CHECK(test::Until([&] { return rig.Error(); }, 2));
  CHECK_EQ((*rig.Error())["code"].Str(), S("no_output"));
  CHECK_EQ(rig.States().back(), S("paused"));
  // Plugged in again: play carries on from there.
  rig.heard->none = false;
  rig.events.clear();
  rig.host->Send(R"({"cmd":"play"})");
  CHECK(rig.State("playing"));
  CHECK(rig.Time() > 2 && rig.Time() < 5);
}

TEST(audio_host, ChangingSongsAtOnceKeepsOnlyTheLast) {
  Rig rig(1);
  for (const char* id : {"flac", "cbr", "m4a", "opus", "flac"}) rig.Load(id);
  CHECK(rig.State("playing"));
  rig.Load("cbr", true, 10);
  CHECK(rig.State("playing"));
  test::Wait(async::Sleep(0.15));
  CHECK(rig.Playing() > 9);
  CHECK(!rig.Error());
}
