#include "test.h"
#include <windows.h>
#include <cstdlib>
#include "fake_http.h"
#include "files.h"
#include "update.h"

using namespace som;
namespace up = som::update;
using fake::HttpReply;
using fake::HttpRequest;
using fake::HttpServer;
using S = std::string;

static S Manifest(const S& version, const S& url, const S& hash) {
  return "{\"version\":\"" + version + "\",\"url\":\"" + url + "\",\"sha256\":\"" + hash + "\"}";
}

TEST(update, VersionsAndManifests) {
  CHECK(up::CompareVersions("0.10.0", "0.9.2") > 0 && up::CompareVersions("1.0", "1.0.0") == 0 && up::CompareVersions("0.3.0", "0.4.0") < 0);
  up::Manifest m;
  const S hash(64, 'a');
  CHECK(up::ParseManifest("\xEF\xBB\xBF" + Manifest("0.5.0", "https://x.test/a.exe", S(64, 'A')), m)); // with a byte-order mark
  CHECK(m.sha256 == hash && m.version == "0.5.0");
  CHECK(!up::ParseManifest(Manifest("0.5.0", "http://x.test/a.exe", hash), m)); // only this PC may skip https
  CHECK(up::ParseManifest(Manifest("0.5.0", "http://127.0.0.1:8000/a.exe", hash), m));
  CHECK(!up::ParseManifest(Manifest("0.5.0", "https://x.test/a.exe", "abc"), m));
  CHECK(!up::ParseManifest(Manifest("..\\..\\evil", "https://x.test/a.exe", hash), m));
  CHECK(!up::ParseManifest("not json", m));
}

TEST(update, OnlyAVerifiedInstallerIsKept) {
  test::NewProfile();
  const S payload = "a pretend installer";
  S answer;
  HttpServer server([&](const HttpRequest& r, HttpReply& reply) {
    if (r.path == "/latest.json") reply.Full(200, "application/json", answer);
    else reply.Full(200, "application/octet-stream", payload);
  });
  _putenv_s("SOM_UPDATE_URL", server.Url("/latest.json").c_str());
  up::Init(false);
  CHECK(up::Available() && up::GetState() == up::State::Idle);
  const auto check = [&](const S& manifest, bool manual) {
    answer = manifest;
    up::Check(manual);
    CHECK(test::Until([] { return up::GetState() != up::State::Checking && up::GetState() != up::State::Downloading; }));
  };
  check(Manifest(SOM_VERSION, server.Url("/a.exe"), S(64, 'a')), true);
  CHECK(up::GetState() == up::State::UpToDate);
  check(Manifest("999.0.0", server.Url("/a.exe"), S(64, 'a')), true);
  CHECK(up::GetState() == up::State::Failed); // not the file the manifest promised
  const std::wstring saved = files::Local() + L"\\updates\\som-setup-999.0.0.exe";
  CHECK(!files::Read(saved));
  check(Manifest("999.0.0", server.Url("/a.exe"), up::Sha256Hex(payload)), false);
  CHECK(up::GetState() == up::State::Ready && !up::LastCheckManual() && up::AvailableVersion() == "999.0.0");
  CHECK_EQ(files::Read(saved).value_or(""), payload);
  const size_t asked = server.Requests().size();
  up::Check(true); // one is waiting already
  test::Settle();
  CHECK_EQ(server.Requests().size(), asked);
  up::Init(false);
  CHECK(!files::Read(saved)); // cleared at the next launch
  _putenv_s("SOM_UPDATE_URL", "");
}
