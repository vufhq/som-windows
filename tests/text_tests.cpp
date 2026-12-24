#include "test.h"
#include <windows.h>
#include <icu.h>
#include <algorithm>
#include "fixtures.h"
#include "text.h"

using namespace som;
using S = std::string;

TEST(text, FoldsAccentsCapitalsAndWidthLikeSwift) {
  CHECK_EQ(text::Fold("Beyoncé"), S("beyonce"));
  CHECK_EQ(text::Fold("BEYONCE\xCC\x81"), S("beyonce")); // e and a separate accent
  CHECK_EQ(text::Fold("Ünïcödé Ångström"), S("unicode angstrom"));
  CHECK_EQ(text::Fold("Straße"), S("strasse"));
  CHECK_EQ(text::Fold("Sigur Rós"), S("sigur ros"));
  // Letters of their own, not accented ones.
  CHECK_EQ(text::Fold("Mø Łona Đ"), S("mø łona đ"));
  CHECK_EQ(text::Fold("ＡＢＣ１２３"), S("abc123"));
  CHECK_EQ(text::Fold("ｶﾞ"), S("カ\xE3\x82\x99")); // half-width katakana, its mark kept
  CHECK_EQ(text::Fold("Ελλάδα"), S("ελλαδα"));
  CHECK_EQ(text::Fold("Земфира"), S("земфира"));
  CHECK_EQ(text::Fold("Йй"), S("ии"));
  // Marks elsewhere make a different letter, so they stay.
  CHECK_EQ(text::Fold("がぎ"), S("がぎ"));
  CHECK_EQ(text::Fold("한국어"), S("한국어"));
  CHECK_EQ(text::Fold("ＡÉ", false), S("ａe"));
}

TEST(text, NormalizesTitles) {
  CHECK_EQ(text::Normalize("Don’t Stop (Live!)"), S("dont stop live"));
  CHECK_EQ(text::Normalize("Don't Stop"), S("dont stop"));
  CHECK_EQ(text::Normalize("Simon & Garfunkel"), S("simon and garfunkel"));
  CHECK_EQ(text::Normalize("R&B"), S("r and b"));
  CHECK_EQ(text::Normalize("  AC/DC  "), S("ac dc"));
  CHECK_EQ(text::Normalize("P!nk"), S("p nk"));
  CHECK_EQ(text::Normalize("Beyoncé — Déjà Vu"), S("beyonce deja vu"));
  CHECK_EQ(text::Normalize("宇多田ヒカル「First Love」"), S("宇多田ヒカル first love"));
  CHECK_EQ(text::Normalize("ＹＯＡＳＯＢＩ"), S("yoasobi"));
  CHECK_EQ(text::Normalize("Кино́ — Группа крови"), S("кино группа крови"));
  CHECK_EQ(text::Normalize("½ Way Ⅳ"), S("½ way ⅳ"));
  CHECK_EQ(text::Normalize("ไทย"), S("ไทย"));
  CHECK_EQ(text::Normalize("हिन्दी गीत"), S("हिन्दी गीत"));
  CHECK_EQ(text::Normalize("!!!"), S(""));
  CHECK_EQ(text::Normalize(""), S(""));
  CHECK_EQ(text::Normalize("🎵 Song 🎵"), S("song"));
  CHECK_EQ(text::Normalize("a\xFF" "b"), S("a b")); // broken bytes don't stop it
}

TEST(text, FindsWholeWords) {
  CHECK(text::ContainsWords("drake", "drake"));
  CHECK(text::ContainsWords("drake and future", "drake"));
  CHECK(text::ContainsWords("metro boomin and drake", "drake"));
  CHECK(!text::ContainsWords("drakeo the ruler", "drake"));
  CHECK(!text::ContainsWords("mandrake", "drake"));
  CHECK(text::ContainsWords("mandrake drake", "drake"));
}

TEST(text, SortsAsFinderDoes) {
  std::vector<S> titles = {"Track 10", "track 2", "Émile", "Zebra", "eagle", "Track 1", "Éclair", "ångström", "東京", "Zoë"};
  std::stable_sort(titles.begin(), titles.end(), [](const S& a, const S& b) { return text::CompareNaturally(a, b) < 0; });
  const auto at = [&](const S& t) { return std::find(titles.begin(), titles.end(), t) - titles.begin(); };
  CHECK(at("Track 1") < at("track 2") && at("track 2") < at("Track 10"));
  CHECK(at("eagle") < at("Éclair") && at("Éclair") < at("Émile") && at("Émile") < at("Zebra"));
  CHECK(at("Zebra") < at("Zoë") && at("Zoë") < at("東京"));
  CHECK_EQ(text::CompareNaturally("Same", "Same"), 0);
  CHECK(text::CompareNaturally("007", "8") < 0);
}

TEST(text, CountsCharactersAsAReaderDoes) {
  CHECK_EQ(text::Length("abc"), size_t(3));
  CHECK_EQ(text::Length("é"), size_t(1));
  CHECK_EQ(text::Length("e\xCC\x81"), size_t(1));
  CHECK_EQ(text::Length("👨‍👩‍👧‍👦"), size_t(1));
  CHECK_EQ(text::Length("東京"), size_t(2));
  CHECK_EQ(text::Length("\r\n"), size_t(1));
  CHECK_EQ(text::Prefix("e\xCC\x81tude", 1), S("e\xCC\x81"));
  CHECK_EQ(text::Prefix("👨‍👩‍👧‍👦 family", 1), S("👨‍👩‍👧‍👦"));
  CHECK_EQ(text::Prefix("short", 100), S("short"));
  CHECK_EQ(text::Prefix("東京都庁舎", 2), S("東京"));
  CHECK_EQ(text::Prefix("abc", 0), S(""));
}

TEST(text, TrimsAndChangesCase) {
  CHECK_EQ(text::Trim(" \t\xC2\xA0 hello world\xE3\x80\x80"), S("hello world"));
  CHECK_EQ(text::Trim("\nkept\n"), S("\nkept\n"));
  CHECK_EQ(text::TrimLines("\n  name \r\n"), S("name"));
  CHECK_EQ(text::Trim("   "), S(""));
  CHECK_EQ(text::Lower("ÀÉÎ ΣΑΣ"), S("àéî σας"));
  CHECK_EQ(text::Upper("straße é"), S("STRASSE É"));
  CHECK(text::HasSpace("a b") && text::HasSpace("a\nb") && text::HasSpace("a\xC2\xA0" "b") && !text::HasSpace("ab"));
  CHECK_EQ(text::FindIgnoringCase("Katy Perry FEAT. X", " feat."), size_t(10));
  CHECK_EQ(text::FindIgnoringCase("Katy", " feat."), S::npos);
}

TEST(text, NamesCountriesInEnglish) {
  CHECK_EQ(text::RegionName("DE"), S("Germany"));
  CHECK_EQ(text::RegionName("GB"), S("United Kingdom"));
  CHECK_EQ(text::RegionName("JP"), S("Japan"));
}

// Normalize decides for itself what belongs to one character, for speed. Swift asks for grapheme
// clusters, so check the two agree on the kinds of text found in titles.
TEST(text, CharactersMatchIcu) {
  for (const S s : {"Café del Mar", "हिन्दी गीत", "ไทยแลนด์", "עִבְרִית", "العَرَبِيَّة", "한국어 노래", "がぎぐ", "👍🏽 ok", "👨‍👩‍👧 home", "ta\xCC\x83o"}) {
    S words;
    for (size_t i = 1; i <= text::Length(s); ++i) {
      const S character = text::Prefix(s, i).substr(text::Prefix(s, i - 1).size());
      const S one = text::Normalize(character);
      if (one.empty()) { if (!words.empty() && words.back() != ' ') words += ' '; }
      else words += one;
    }
    while (!words.empty() && words.back() == ' ') words.pop_back();
    CHECK_EQ(text::Normalize(s), words);
  }
}
