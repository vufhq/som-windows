#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// JSON for API responses and the app's own files. Whole numbers are kept exactly: the IDs of songs,
// albums and artists from the music server are negative 64-bit hashes that a double would corrupt.
// Objects keep their key order and are searched linearly, which suits the modest documents som reads.
namespace som::json {

namespace detail { class Parser; }

class Value {
public:
  enum class Type { Null, Bool, Number, String, Array, Object };
  using Member = std::pair<std::string, Value>;

  Value() = default;
  Value(bool b) : data_(b) {}
  Value(int n) : data_((int64_t)n) {}
  Value(int64_t n) : data_(n) {}
  Value(double n) : data_(n) {}
  Value(const char* s) : data_(std::string(s)) {}
  Value(std::string s) : data_(std::move(s)) {}
  Value(std::string_view s) : data_(std::string(s)) {}
  template <class T> Value(T*) = delete; // a stray pointer must not become `true`

  static Value Array() { Value v; v.data_ = std::vector<Value>(); return v; }
  static Value Object() { Value v; v.data_ = std::vector<Member>(); return v; }

  static Value Parse(std::string_view text, bool* ok = nullptr);

  Type type() const;
  bool IsNull() const { return type() == Type::Null; }
  bool IsString() const { return type() == Type::String; }
  bool IsNumber() const { return type() == Type::Number; }
  bool IsBool() const { return type() == Type::Bool; }
  bool IsArray() const { return type() == Type::Array; }
  bool IsObject() const { return type() == Type::Object; }
  // A number written without a fraction or exponent that fits 64 bits, held exactly.
  bool IsExactInt() const { return std::holds_alternative<int64_t>(data_); }

  // Member lookup; a null value when absent or when this is not an object.
  const Value& operator[](std::string_view key) const;
  bool Has(std::string_view key) const;
  // Array elements; empty when this is not an array.
  const std::vector<Value>& Items() const;
  // Object members in order; empty when this is not an object.
  const std::vector<Member>& Members() const;

  std::string Str(std::string_view fallback = {}) const; // strings, and numbers as text
  double Num(double fallback = 0) const;
  int64_t Int(int64_t fallback = 0) const; // exact for whole numbers, also when sent as text
  bool Bool(bool fallback = false) const;

  // Building. Set replaces a member that is already there. Both return *this for chaining.
  Value& Set(std::string_view key, Value v);
  Value& Push(Value v);

private:
  friend class detail::Parser;
  std::variant<std::monostate, bool, int64_t, double, std::string, std::vector<Value>, std::vector<Member>> data_;
};

std::string Quote(std::string_view s);

struct Style {
  bool pretty = false;
  bool sortedKeys = false;
};
// The document as text. Doubles are written in the shortest form that reads back the same; NaN and
// infinity, which JSON has no way to write, become null.
std::string Write(const Value& v, Style style = {});

} // namespace som::json
