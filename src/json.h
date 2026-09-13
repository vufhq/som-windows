#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A small JSON reader for API responses and the app's own library file. Objects keep their key
// order and are searched linearly, which suits the modest documents the app reads.
namespace som::json {

namespace detail { class Parser; }

class Value {
public:
  enum class Type { Null, Bool, Number, String, Array, Object };

  static Value Parse(std::string_view text, bool* ok = nullptr);

  Type type() const { return type_; }
  bool IsNull() const { return type_ == Type::Null; }

  // Member lookup; a null value when absent or when this is not an object.
  const Value& operator[](std::string_view key) const;
  // Array elements; empty when this is not an array.
  const std::vector<Value>& Items() const { return array_; }

  std::string Str(std::string_view fallback = {}) const; // strings, and numbers as text
  double Num(double fallback = 0) const;
  int64_t Int(int64_t fallback = 0) const;
  bool Bool(bool fallback = false) const;

private:
  friend class detail::Parser;
  Type type_ = Type::Null;
  bool bool_ = false;
  double number_ = 0;
  std::string string_;
  std::vector<Value> array_;
  std::vector<std::pair<std::string, Value>> object_;
};

std::string Quote(std::string_view s);

} // namespace som::json
