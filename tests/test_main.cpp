#include "test.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include "files.h"

namespace test {
namespace {
int g_failures = 0;
std::filesystem::path g_root;
int g_profiles = 0;
} // namespace

std::vector<Case>& Cases() { static std::vector<Case> cases; return cases; }

void Fail(const char* file, int line, const std::string& what) {
  ++g_failures;
  const char* name = strrchr(file, '\\');
  printf("    FAILED %s:%d  %s\n", name ? name + 1 : file, line, what.c_str());
}

void Settle() { som::async::RunReady(); }

bool Until(const std::function<bool()>& done, double seconds) {
  const double end = som::async::Now() + seconds;
  for (;;) {
    som::async::RunReady();
    if (done()) return true;
    if (som::async::Now() > end) return false;
    Sleep(1);
  }
}

std::wstring NewProfile() {
  const std::wstring folder = (g_root / std::to_wstring(++g_profiles)).wstring();
  som::files::MakeFolder(folder);
  som::files::SetProfile(folder);
  return folder;
}

} // namespace test

int main(int argc, char** argv) {
  using namespace test;
  SetConsoleOutputCP(CP_UTF8);
  if (argc > 1 && !strcmp(argv[1], "--groups")) {
    std::set<std::string> groups;
    for (const Case& c : Cases()) groups.insert(c.group);
    for (const auto& g : groups) puts(g.c_str());
    return 0;
  }
  const char* group = argc > 1 ? argv[1] : nullptr;
  const char* only = argc > 2 ? argv[2] : nullptr;
  g_root = std::filesystem::temp_directory_path() / ("som-tests-" + std::to_string(GetCurrentProcessId()));
  std::error_code ignored;
  std::filesystem::remove_all(g_root, ignored); // left by one that was stopped, whose number Windows has given out again
  NewProfile(); // from the start: no test may ever see the real one
  int ran = 0, failed = 0;
  for (const Case& c : Cases()) {
    if ((group && strcmp(group, c.group)) || (only && strcmp(only, c.name))) continue;
    const int before = g_failures;
    c.run();
    som::async::Reset();
    ++ran;
    if (g_failures != before) { ++failed; printf("  FAIL %s.%s\n", c.group, c.name); }
    fflush(stdout);
  }
  std::filesystem::remove_all(g_root, ignored);
  printf("%d tests, %d failed\n", ran, failed);
  fflush(stdout);
  // A group that runs nothing is a mistake in CMakeLists.txt, not a pass.
  ExitProcess(ran == 0 || failed ? 1 : 0);
}
