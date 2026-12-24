// Words, symbols, smoke, genre cards and glass, drawn without a window. The smoke's tests are the Mac's
// FluidTests.
#include <algorithm>
#include <cmath>
#include <set>
#include "backdrop.h"
#include "genre.h"
#include "look.h"
#include "offscreen.h"
#include "seersucker.h"
#include "smoke.h"
#include "test.h"
#include "type.h"

using namespace som;
using offscreen::Picture;
using offscreen::Pixel;
using offscreen::Screen;

namespace {

constexpr Vec3 kPurple{191 / 255.0f, 90 / 255.0f, 242 / 255.0f}, kPage{5 / 255.0f, 5 / 255.0f, 5 / 255.0f};
float Sum(Vec3 v) { return v.x + v.y + v.z; }

std::vector<Pixel> Render(Smoke& smoke, int width, int height, int steps) {
  smoke.Resize((float)width, (float)height);
  smoke.Run(steps);
  const gpu::Texture target = gpu::MakeTexture(width, height, DXGI_FORMAT_R8G8B8A8_UNORM, gpu::Draw);
  smoke.DrawInto(target);
  return Screen::Read(target).pixels;
}

int Lit(const Picture& picture, int x0, int y0, int x1, int y1, int above = 90) {
  int count = 0;
  for (int y = std::max(0, y0); y < std::min(picture.height, y1); ++y)
    for (int x = std::max(0, x0); x < std::min(picture.width, x1); ++x) count += picture.At(x, y).Sum() > above;
  return count;
}
Picture DrawText(Screen& screen, std::string_view text, const type::Style& style, float width = FLT_MAX, float blur = 0) {
  screen.Frame([&] { type::Draw(ImGui::GetBackgroundDrawList(), {10, 10}, IM_COL32_WHITE, text, style, width, blur); }, IM_COL32(0, 0, 0, 255));
  return screen.Read();
}

} // namespace

// --- Smoke ---

TEST(smoke, ThePaletteIsBuiltAroundTheAccent) {
  const auto palette = Smoke::Palette::Around(kPurple, kPage);
  CHECK(palette.stops[0] == Vec3{});
  CHECK(palette.stops[3] == kPurple);
  CHECK(palette.background == kPage);
  // Darker shades below the accent and a lighter tint above it, all of the same hue.
  for (int i = 1; i < 5; ++i) {
    const Vec3 stop = palette.stops[i];
    CHECK(Sum(stop) > Sum(palette.stops[i - 1]));
    CHECK(stop.z > stop.x && stop.x > stop.y);
    CHECK(std::max({stop.x, stop.y, stop.z}) <= 1);
  }
  // White makes silver smoke.
  for (const Vec3 stop : Smoke::Palette::Around({1, 1, 1}, kPage).stops) CHECK(stop.x == stop.y && stop.y == stop.z);
}

TEST(smoke, TheStirrerWandersTheUpperPageAtItsOwnSpeed) {
  Stirrer stirrer;
  float fastest = 0, travelled = 0, minX = 9, maxX = -9, minY = 9, maxY = -9;
  for (int i = 0; i < 60 * 120; ++i) {
    const auto move = stirrer.Step(1.0f / 60);
    const float length = std::hypot(move.movement.x, move.movement.y);
    fastest = std::max(fastest, length);
    travelled += length;
    minX = std::min(minX, move.position.x), maxX = std::max(maxX, move.position.x);
    minY = std::min(minY, move.position.y), maxY = std::max(maxY, move.position.y);
  }
  CHECK(fastest <= Stirrer::kSpeed / 60 + 1e-5f);
  CHECK(travelled > Stirrer::kSpeed * 100); // it hardly ever stops
  CHECK(minX >= -0.8f - 1e-4f && maxX <= 0.8f + 1e-4f);
  CHECK(minY >= -0.85f - 1e-4f && maxY <= 0.3f + 1e-4f);
}

TEST(smoke, StepsKeepToSixtyASecondWhateverTheFrameRate) {
  const auto total = [](int frames) {
    Smoke smoke;
    int sum = 0;
    for (int i = 0; i < frames; ++i) sum += smoke.Steps(1.0 / frames);
    return sum;
  };
  CHECK_EQ(total(120), 60);
  CHECK_EQ(total(30), 60);
  // A long pause doesn't come back as a burst.
  Smoke smoke;
  CHECK_EQ(smoke.Steps(5), 4);
  CHECK_EQ(smoke.Steps(-1), 0);
}

TEST(smoke, ItMovesInTheAccentAndFadesIntoThePage) {
  Screen screen(16, 16);
  CHECK(Smoke::Available());
  Smoke smoke;
  smoke.palette = Smoke::Palette::Around(kPurple, kPage);
  smoke.strength = 1;
  const auto first = Render(smoke, 160, 300, Smoke::kWarmUpSteps), later = Render(smoke, 160, 300, 120);
  const Pixel page{5, 5, 5};
  const auto smoky = [&](const std::vector<Pixel>& p) { return std::count_if(p.begin(), p.end(), [&](const Pixel& x) { return x.DistanceTo(page) > 30; }); };
  CHECK(smoky(first) > (long long)first.size() / 50); // there is smoke to see
  const Pixel brightest = *std::max_element(first.begin(), first.end(), [](const Pixel& a, const Pixel& b) { return a.Sum() < b.Sum(); });
  CHECK(brightest.b > brightest.g && brightest.r > brightest.g); // and it is purple
  CHECK(first != later);                                        // and it moves
  // The last rows have faded into the page exactly, grain and all.
  CHECK(std::all_of(first.end() - 160 * 2, first.end(), [&](const Pixel& p) { return p == page; }));
  // A resize keeps what is moving rather than starting over.
  const auto wider = Render(smoke, 240, 300, 0);
  CHECK(smoky(wider) > (long long)wider.size() / 50);
}

TEST(smoke, ItDrawsOnlyInItsOwnPartOfTheWindow) {
  Screen screen(200, 200);
  Smoke smoke;
  smoke.palette = Smoke::Palette::Around({1, 1, 1}, {0, 0, 1});
  screen.Frame([&] {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRectFilled({0, 0}, {40, 200}, IM_COL32(255, 0, 0, 255));
    dl->PushClipRect({40, 0}, {200, 150});
    smoke.Draw(dl, {40, 0}, {200, 200}, 1, screen.time, false);
    dl->PopClipRect();
    dl->AddRectFilled({100, 100}, {120, 120}, IM_COL32(0, 255, 0, 255)); // drawing goes on as before
  }, IM_COL32(0, 0, 0, 255));
  const Picture picture = screen.Read();
  CHECK((picture.At(20, 100) == Pixel{255, 0, 0}));
  CHECK(picture.At(60, 140).b > 100);
  CHECK((picture.At(60, 170) == Pixel{0, 0, 0}));
  CHECK((picture.At(110, 110) == Pixel{0, 255, 0}));
}

// --- Genre cards ---

TEST(seersucker, EveryGenreHasAPaletteOfItsOwn) {
  std::set<std::string> used;
  for (const MusicGenre& genre : MusicGenre::All()) used.insert(SeersuckerPalette::For(genre).name);
  CHECK_EQ(used.size(), MusicGenre::All().size());
  CHECK_EQ(SeersuckerPalette::All().size(), (size_t)30);
}

TEST(seersucker, AServersGenresGetTheSamePaletteEveryTime) {
  const auto name = [](const char* genre) { return std::string(SeersuckerPalette::ForGenre(genre).name); };
  CHECK_EQ(name("Hip Hop"), std::string("amethyst")); // Hip-Hop/Rap's
  CHECK_EQ(name("rap"), std::string("amethyst"));
  CHECK_EQ(name("Techno"), std::string("neon"));      // one of Electronic's other names
  // Not one of Apple's: picked by its name. Worked out apart from this code, from the Mac's hash, FNV-1a of "vaporwave" % 30.
  CHECK_EQ(name("Vaporwave"), std::string("abyssal"));
  CHECK(std::abs(SeersuckerPalette::Phase("Pop") - 500 * 0.73) < 1e-9);
}

TEST(seersucker, ACardMovesAtItsOwnPaceAndHoldsStillWhenAsked) {
  Screen screen(200, 120);
  Seersucker card(SeersuckerPalette::ForGenre("Pop"), 12);
  const auto draw = [&](double at, bool still) {
    screen.Frame([&] { card.Draw(ImGui::GetBackgroundDrawList(), {10, 10}, {190, 110}, 16, 1, at, still); }, IM_COL32(0, 0, 0, 255));
    return screen.Read().pixels;
  };
  const auto first = draw(1, false);
  CHECK(std::any_of(first.begin(), first.end(), [](const Pixel& p) { return p.Sum() > 300; }));
  CHECK(draw(1.01, false) == first); // too soon for its next frame
  const auto moved = draw(1.1, false);
  CHECK(moved != first);
  CHECK(draw(2, true) == moved);
}

// --- Words ---

TEST(type, ALineIsAsTallAsOnTheMac) {
  CHECK_EQ(type::LineHeight({.size = 13}), 16.0f);
  CHECK_EQ(type::LineHeight({.size = 30}), 36.0f);
}

TEST(type, TextThatIsTooLongEndsInDots) {
  Screen screen(400, 100);
  const type::Style style{.size = 15};
  const char* text = "A title that is much too long for its place";
  const float whole = type::Measure(text, style).x;
  CHECK(whole > 200);
  CHECK(type::Measure(text, style, 120).x <= 120);
  CHECK(type::Measure(text, style, 120).x > 90);
  CHECK_EQ(type::Measure(text, style, whole).x, whole); // and not when it just fits
  CHECK_EQ(type::Measure(text, style, 120).y, type::LineHeight(style));
  const Picture cut = DrawText(screen, text, style, 120);
  CHECK(Lit(cut, 10, 0, 130, 100) > 100);
  CHECK_EQ(Lit(cut, 132, 0, 400, 100), 0);
}

TEST(type, WrappingStopsAtTheLinesThereAre) {
  Screen screen(300, 200);
  type::Style style{.size = 13, .lines = 2};
  const char* text = "A description that goes on for much longer than the two lines it is given in the page's heading";
  CHECK_EQ(type::Measure(text, style, 150).y, 2 * type::LineHeight(style));
  CHECK_EQ(type::Measure("Short", style, 150).y, type::LineHeight(style));
  const Picture two = DrawText(screen, text, style, 150);
  CHECK(Lit(two, 0, 10 + 16, 300, 10 + 32) > 50);
  CHECK_EQ(Lit(two, 0, 10 + 34, 300, 200), 0);
  style.lines = 0;
  CHECK(type::Measure(text, style, 150).y >= 4 * type::LineHeight(style));
  style.lineSpacing = 4;
  CHECK_EQ(type::Measure("One\nTwo", style, 150).y, 2 * type::LineHeight(style) + 4);
}

TEST(type, AParagraphCanBeCentred) {
  Screen screen(400, 100);
  // Short enough for one line, and not.
  for (const char* text : {"Find any song", "Search songs, albums and artists from the catalog, and then some more"}) {
    const Picture picture = DrawText(screen, text, {.size = 15, .lines = 0, .align = type::Align::Center}, 300);
    const int left = Lit(picture, 0, 0, 160, 100), right = Lit(picture, 160, 0, 400, 100);
    CHECK(left > 50);
    CHECK(right > left / 2 && right < left * 2);
  }
}
TEST(type, FiguresCanShareAWidth) {
  Screen screen(16, 16);
  type::Style style{.size = 40};
  CHECK(type::Measure("1111", style).x < type::Measure("0000", style).x);
  style.digits = true;
  CHECK_EQ(type::Measure("1111", style).x, type::Measure("0000", style).x);
}

TEST(type, EveryScriptAndSignHasLetters) {
  Screen screen(120, 60);
  const type::Style style{.size = 30};
  const auto missing = DrawText(screen, "\xEF\xBF\xBF", style).pixels; // U+FFFF, which no font has
  std::set<std::vector<int>> seen;
  for (const char* letter : {"™", "∞", "♪", "−", "é", "Ж", "Ω", "宇", "ヒ", "밤", "青", "ف", "ל", "ल", "ไ", "Ġ", "★"}) {
    const Picture picture = DrawText(screen, letter, style);
    CHECK(Lit(picture, 0, 0, 120, 60) > 8);
    CHECK(picture.pixels != missing);
    std::vector<int> shape;
    for (const Pixel& p : picture.pixels) shape.push_back(p.g);
    CHECK(seen.insert(std::move(shape)).second); // the box for a missing letter would come twice
  }
}

TEST(type, JoinedScriptsAreJoined) {
  Screen screen(16, 16);
  const type::Style style{.size = 30};
  // "فيروز": its letters take less room joined than each would by itself.
  const char* letters[] = {"ف", "ي", "ر", "و", "ز"};
  float apart = 0;
  for (const char* letter : letters) apart += type::Measure(letter, style).x;
  CHECK(type::Measure("فيروز", style).x < apart * 0.9f);
}

TEST(type, RightToLeftTextStartsAtTheLeftLikeTheRest) {
  Screen screen(400, 60);
  const Picture picture = DrawText(screen, "فيروز – نسم علينا الهوى", {.size = 20}, 380);
  CHECK(Lit(picture, 10, 0, 40, 60) > 0);
  CHECK_EQ(Lit(picture, 300, 0, 400, 60), 0);
}

TEST(type, BlurSpreadsTheSameInk) {
  Screen screen(300, 100);
  const type::Style style{.size = 30, .weight = type::Weight::Bold};
  const auto ink = [](const Picture& p) { double sum = 0; for (const Pixel& x : p.pixels) sum += x.g; return sum; };
  const Picture sharp = DrawText(screen, "Lyrics", style), soft = DrawText(screen, "Lyrics", style, FLT_MAX, 3);
  CHECK(std::abs(ink(soft) / ink(sharp) - 1) < 0.05);
  const auto brightest = [](const Picture& p) { int most = 0; for (const Pixel& x : p.pixels) most = std::max(most, x.g); return most; };
  CHECK(brightest(sharp) > 240);
  CHECK(brightest(soft) < 200);
}

TEST(type, DrawingTheSameWordsAgainCostsNoRoom) {
  Screen screen(1200, 700);
  for (int frame = 0; frame < 50; ++frame)
    screen.Frame([&] {
      for (int i = 0; i < 40; ++i) type::Draw(ImGui::GetBackgroundDrawList(), {10, i * 16.0f}, IM_COL32_WHITE, "Row " + std::to_string(i), {.size = 13});
    });
  CHECK_EQ(type::Pages(), 1);
  // Far more words than there is room for: old ones make way, and what is drawn is still right.
  const Picture before = DrawText(screen, "Row 7", {.size = 13});
  for (int frame = 0; frame < 40; ++frame)
    screen.Frame([&] {
      for (int i = 0; i < 16; ++i) type::Draw(ImGui::GetBackgroundDrawList(), {10, i * 40.0f}, IM_COL32_WHITE, "A long line of large words, number " + std::to_string(frame * 100 + i), {.size = 36});
    });
  CHECK(type::Pages() <= 4);
  CHECK(DrawText(screen, "Row 7", {.size = 13}).pixels == before.pixels);
}

TEST(type, EverySymbolIsDrawnInItsPlace) {
  for (const float size : {12.0f, 17.0f, 40.0f}) {
    Screen screen(100, 100);
    for (int i = 0; i < (int)type::Icon::Count; ++i) {
      screen.Frame([&] { type::Symbol(ImGui::GetBackgroundDrawList(), (type::Icon)i, {50, 50}, size, IM_COL32_WHITE); }, IM_COL32(0, 0, 0, 255));
      const Picture picture = screen.Read();
      const int reach = (int)std::ceil(size * 0.62f) + 1;
      CHECK(Lit(picture, 0, 0, 100, 100) > (int)(size / 2));
      CHECK_EQ(Lit(picture, 50 - reach, 50 - reach, 50 + reach, 50 + reach), Lit(picture, 0, 0, 100, 100));
    }
  }
}

// --- Glass, shadows and the full player's backdrop ---

TEST(effects, GlassBlursAndTintsWhatIsBehindIt) {
  Screen screen(400, 300);
  screen.Frame([&] {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (int x = 0; x < 400; x += 8) dl->AddRectFilled({(float)x, 0}, {(float)x + 4, 300}, IM_COL32_WHITE); // stripes
    gpu::Glass(dl, 1, {100, 100}, {300, 160}, 16, 20, 1, IM_COL32(0, 0, 0, 0));
    gpu::Glass(dl, 2, {100, 200}, {300, 260}, 16, 20, 1, IM_COL32(255, 0, 0, 128));
    dl->AddRectFilled({140, 120}, {150, 130}, IM_COL32(0, 0, 255, 255)); // what is on the glass is sharp
  }, IM_COL32(0, 0, 0, 255));
  const Picture picture = screen.Read();
  for (int x = 180; x < 200; ++x) CHECK(std::abs(picture.At(x, 130).g - 128) < 12);
  CHECK(picture.At(190, 230).r > 170 && picture.At(190, 230).g < 80);
  CHECK((picture.At(145, 125) == Pixel{0, 0, 255}));
  CHECK((picture.At(101, 101) == picture.At(101, 50))); // its corners are round
  CHECK((picture.At(10, 280) == picture.At(10, 10)));
}

TEST(effects, AShadowIsSoftAndLiesBelow) {
  Screen screen(300, 300);
  screen.Frame([&] { type::Shadow(ImGui::GetBackgroundDrawList(), {100, 100}, {200, 200}, 10, 12, 16, IM_COL32(0, 0, 0, 128)); }, IM_COL32_WHITE);
  const Picture picture = screen.Read();
  CHECK(std::abs(picture.At(150, 160).g - 127) <= 4);
  CHECK(std::abs(picture.At(150, 216).g - 191) <= 8); // half as dark along its own edge
  CHECK(picture.At(150, 100).g > picture.At(150, 200).g);
  CHECK((picture.At(150, 20) == Pixel{255, 255, 255}));
}

TEST(effects, TheBackdropIsTheCoverOutOfFocus) {
  Screen screen(400, 300);
  std::vector<uint8_t> cover(200 * 200 * 4, 255);
  for (int y = 0; y < 200; ++y)
    for (int x = 0; x < 200; ++x) {
      uint8_t* p = &cover[(size_t)(y * 200 + x) * 4];
      p[0] = x < 100 ? 200 : 40;
      p[1] = 60;
      p[2] = x < 100 ? 40 : 200;
    }
  Backdrop backdrop;
  const auto little = Backdrop::Shrink(cover.data(), 200, 200);
  screen.Frame([&] { backdrop.Draw(ImGui::GetBackgroundDrawList(), {0, 0}, {400, 300}, 1, "a", little); });
  const Picture picture = screen.Read();
  CHECK(picture.At(2, 150).r > 170 && picture.At(2, 150).b < 90);   // no dark edges
  CHECK(picture.At(397, 150).b > 170 && picture.At(397, 150).r < 90);
  const Pixel middle = picture.At(200, 150);
  CHECK(std::abs(middle.r - middle.b) < 16);
  for (int x = 1; x < 400; ++x) CHECK(std::abs(picture.At(x, 150).r - picture.At(x - 1, 150).r) <= 3); // and no hard ones
}

TEST(effects, AccentsAreTheMacs) {
  CHECK_EQ(std::size(look::kAccents), (size_t)8);
  CHECK_EQ(std::string(look::AccentNamed("purple").title), std::string("Purple"));
  CHECK_EQ(std::string(look::AccentNamed("mauve").id), std::string("white"));
  CHECK(look::AccentNamed("orange").On() == look::kOnInk);
  CHECK(look::AccentNamed("red").On() == IM_COL32_WHITE);
}
