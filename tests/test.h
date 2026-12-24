#pragma once
#include <cstdlib>
#include <functional>
#include <sstream>
#include <string>
#include <vector>
#include "async.h"

// A very small test runner. TEST(group, Name) registers itself; `som_tests <group>` runs one group,
// which is how CTest runs them side by side.
namespace test {

struct Case { const char* group; const char* name; std::function<void()> run; };
std::vector<Case>& Cases();
void Fail(const char* file, int line, const std::string& what);

struct Register { Register(const char* group, const char* name, std::function<void()> run) { Cases().push_back({group, name, std::move(run)}); } };

template <class T> std::string Show(const T& value) {
  if constexpr (requires(std::ostringstream& s) { s << value; }) { std::ostringstream s; s.precision(17); s << value; return s.str(); }
  else return "(value)";
}
template <class T> std::string Show(const std::vector<T>& list) {
  std::string out;
  for (const T& item : list) out += (out.empty() ? "" : ", ") + Show(item);
  return "[" + out + "]";
}
template <class A, class B> void Equal(const A& a, const B& b, const char* text, const char* file, int line) {
  if (!(a == b)) Fail(file, line, std::string(text) + "\n      got      " + Show(a) + "\n      expected " + Show(b));
}

// Runs the UI thread's queue until `done`, or fails after `seconds`.
bool Until(const std::function<bool()>& done, double seconds = 10);
// Runs what is ready, and nothing that has to wait.
void Settle();
template <class T> T Wait(som::Task<T> task, double seconds = 10) {
  if (!Until([&] { return task.Done(); }, seconds)) { 
    Fail(__FILE__, __LINE__, "a task never finished");
    if constexpr (std::is_default_constructible_v<T>) return T{};
    else if constexpr (!std::is_void_v<T>) std::exit(1); // there is nothing to carry on with
  }
  if constexpr (!std::is_void_v<T>) return task.Value();
}
// A fresh, empty profile folder for this test, so nothing touches the real library.
std::wstring NewProfile();

} // namespace test

#define TEST(group, name) \
  static void Test_##group##_##name(); \
  static test::Register register_##group##_##name(#group, #name, Test_##group##_##name); \
  static void Test_##group##_##name()
#define CHECK(condition) do { if (!(condition)) test::Fail(__FILE__, __LINE__, #condition); } while (0)
#define CHECK_EQ(actual, expected) test::Equal((actual), (expected), #actual " == " #expected, __FILE__, __LINE__)
// Stops the test when what follows would make no sense.
#define REQUIRE(condition) do { if (!(condition)) { test::Fail(__FILE__, __LINE__, #condition); return; } } while (0)
