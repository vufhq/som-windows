#include "test.h"
#include <windows.h>
#include "files.h"
#include "secrets.h"

using namespace som;

TEST(secrets, KeepsReplacesAndForgets) {
  test::NewProfile();
  CHECK(!secrets::Get(secrets::kLibraryApiKey));
  CHECK(secrets::Set(secrets::kLibraryApiKey, "first"));
  CHECK(secrets::Set(secrets::kLibraryApiKey, "s\xC3\xA9""cond"));
  CHECK_EQ(secrets::Get(secrets::kLibraryApiKey).value_or(""), std::string("s\xC3\xA9""cond"));
  CHECK(secrets::Set(secrets::kLibraryApiKey, ""));
  CHECK(!secrets::Get(secrets::kLibraryApiKey));
  CHECK(secrets::Set(secrets::kLibraryApiKey, "")); // nothing to remove is fine
}

TEST(secrets, HoldsMoreThanCredentialManagerCan) {
  test::NewProfile();
  const std::string session(12000, 'x');
  CHECK(secrets::Set(secrets::kAccountSession, session));
  CHECK(secrets::Get(secrets::kAccountSession).value_or("") == session);
}

TEST(secrets, IsEncryptedOnDiskAndTiedToItsName) {
  const std::wstring profile = test::NewProfile();
  secrets::Set(secrets::kLibraryApiKey, "plain-to-see");
  const std::wstring folder = files::Local() + L"\\secrets\\";
  const auto raw = files::Read(folder + L"music-server-api-key.bin");
  REQUIRE(raw.has_value());
  CHECK(raw->find("plain-to-see") == std::string::npos);
  // A sealed file moved to another secret's name, or damaged, is not accepted.
  files::Write(folder + L"account-session.bin", *raw);
  CHECK(!secrets::Get(secrets::kAccountSession));
  std::string broken = *raw;
  broken[broken.size() / 2] ^= 1;
  files::Write(folder + L"music-server-api-key.bin", broken);
  CHECK(!secrets::Get(secrets::kLibraryApiKey));
}

TEST(files, WriteReplacesAndLeavesNothingBehind) {
  const std::wstring profile = test::NewProfile();
  const std::wstring path = files::Roaming() + L"\\library.json";
  CHECK(files::Write(path, "one"));
  CHECK(files::Write(path, "two"));
  CHECK_EQ(files::Read(path).value_or(""), std::string("two"));
  WIN32_FIND_DATAW data;
  int count = 0;
  HANDLE find = FindFirstFileW((files::Roaming() + L"\\*").c_str(), &data);
  do count += !(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY); while (FindNextFileW(find, &data));
  FindClose(find);
  CHECK_EQ(count, 1);
  CHECK(!files::Read(files::Roaming() + L"\\missing.json"));
}
