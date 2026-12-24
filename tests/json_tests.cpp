#include "test.h"
#include <cmath>
#include <cstdint>
#include <limits>
#include "json.h"

using som::json::Value;

TEST(json, ServerIdsNearInt64MinRoundTrip) {
  for (int64_t id : {INT64_MIN, INT64_MIN + 1, INT64_MIN + 2, (int64_t)-9223372036854775000, (int64_t)-9007199254740993, (int64_t)-1,
                     (int64_t)0, (int64_t)9007199254740993, INT64_MAX - 1, INT64_MAX}) {
    Value song = Value::Object();
    song.Set("trackId", id);
    bool ok = false;
    const Value back = Value::Parse(som::json::Write(song), &ok);
    CHECK(ok);
    CHECK_EQ(back["trackId"].Int(), id);
    CHECK(back["trackId"].IsExactInt());
    CHECK_EQ(back["trackId"].Str(), std::to_string(id)); // and as text, for servers that send IDs as numbers
  }
}

TEST(json, WholeNumbersSentAsTextStayExact) {
  const Value v = Value::Parse(R"({"id":"-9223372036854775807","n":"12.5","bad":"twelve"})");
  CHECK_EQ(v["id"].Int(), INT64_MIN + 1);
  CHECK_EQ(v["n"].Num(), 12.5);
  CHECK_EQ(v["n"].Int(), 12);
  CHECK_EQ(v["bad"].Int(-7), -7);
}

TEST(json, NumbersBeyond64BitsBecomeDoublesInsteadOfWrapping) {
  const Value v = Value::Parse("[9223372036854775808, -9223372036854775809, 1e300, 1.5e3]");
  CHECK(!v.Items()[0].IsExactInt());
  CHECK_EQ(v.Items()[0].Num(), 9223372036854775808.0);
  CHECK_EQ(v.Items()[0].Int(5), 5); // no undefined conversion
  CHECK_EQ(v.Items()[2].Int(5), 5);
  CHECK_EQ(v.Items()[3].Int(), 1500);
}

TEST(json, RefusesWhatIsNotJson) {
  for (const char* text : {"", "{", "[1,]", "{\"a\":}", "+1", "01", "1.", ".5", "1e", "-", "nul", "\"abc", "[1] 2", "{\"a\" 1}", "NaN"}) {
    bool ok = true;
    Value::Parse(text, &ok);
    if (ok) test::Fail(__FILE__, __LINE__, std::string("accepted: ") + text);
  }
}

TEST(json, TextWithEveryKindOfCharacterRoundTrips) {
  const std::string text = std::string("quote \" slash \\ / tab\t line\n return\r bell\x07 é 日本語 🎵 ") + '\0' + "end";
  Value v = Value::Array();
  v.Push(text);
  CHECK(Value::Parse(som::json::Write(v)).Items()[0].Str() == text);
  const char* escaped = R"("\ud83c\udfb5\u00e9\/")";
  CHECK_EQ(Value::Parse(escaped).Str(), std::string("🎵é/"));
  // Half a surrogate pair is replaced; what follows it is kept.
  const char* halves = R"("a\ud83cb\u0041\udfb5")";
  CHECK_EQ(Value::Parse(halves).Str(), std::string("a\xEF\xBF\xBD" "bA\xEF\xBF\xBD"));
  const char* notAPair = R"("\ud83c\u0041")";
  CHECK_EQ(Value::Parse(notAPair).Str(), std::string("\xEF\xBF\xBD" "A"));
}

TEST(json, DoublesReadBackTheSame) {
  for (double d : {0.1, 1.0 / 3, 1766534400.123456, 1e-9, 5e-324, 1.7976931348623157e308, -2.5, 3.0}) {
    CHECK_EQ(Value::Parse(som::json::Write(d)).Num(), d);
  }
  CHECK_EQ(som::json::Write(std::numeric_limits<double>::quiet_NaN()), std::string("null"));
  CHECK_EQ(som::json::Write(INFINITY), std::string("null"));
}

TEST(json, WriterSortsIndentsAndReplaces) {
  Value v = Value::Object();
  v.Set("b", 1).Set("a", Value::Array().Push(true).Push(Value())).Set("b", 2).Set("empty", Value::Object());
  CHECK_EQ(som::json::Write(v), std::string(R"({"b":2,"a":[true,null],"empty":{}})"));
  CHECK_EQ(som::json::Write(v, {true, true}), std::string("{\n  \"a\": [\n    true,\n    null\n  ],\n  \"b\": 2,\n  \"empty\": {}\n}"));
}

TEST(json, DeepNestingIsRefusedRatherThanOverflowing) {
  bool ok = true;
  Value::Parse(std::string(100000, '['), &ok);
  CHECK(!ok);
}
