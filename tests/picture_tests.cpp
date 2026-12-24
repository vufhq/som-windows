#include "test.h"
#include "picture.h"

using som::Picture;

namespace {
// An uncompressed 24-bit BMP, which Windows reads like any other picture: `color(x, y)` is 0xRRGGBB.
template <class F> std::string Bitmap(int w, int h, F color) {
  const uint32_t row = (uint32_t)(w * 3 + 3) & ~3u, size = 54 + row * (uint32_t)h;
  std::string out(size, '\0');
  const auto put = [&](size_t at, uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) out[at + i] = (char)(v >> (8 * i)); };
  out[0] = 'B'; out[1] = 'M';
  put(2, size, 4); put(10, 54, 4); put(14, 40, 4); put(18, (uint32_t)w, 4); put(22, (uint32_t)h, 4); put(26, 1, 2); put(28, 24, 2);
  for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) put(54 + (size_t)(h - 1 - y) * row + x * 3, color(x, y), 3);
  return out;
}
uint32_t At(const Picture& p, int x, int y) {
  const uint8_t* c = &p.rgba[((size_t)y * p.width + x) * 4];
  return (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
}
}

TEST(picture, KeepsTheMiddleSquareOfAWidePicture) {
  const auto p = Picture::Decode(Bitmap(8, 4, [](int x, int y) { return x < 2 || x >= 6 ? 0xFF0000u : y == 0 ? 0x00FF00u : 0x0000FFu; }), 100);
  REQUIRE(p && p->width == 4 && p->height == 4);
  for (int x = 0; x < 4; ++x) CHECK(At(*p, x, 0) == 0x00FF00 && At(*p, x, 3) == 0x0000FF); // red green blue, the right way up
  CHECK_EQ((int)p->rgba[3], 255);
}

TEST(picture, ScalesDownAServersOversizedCover) {
  const auto p = Picture::Decode(Bitmap(1500, 1200, [](int, int) { return 0x336699u; }), 1000);
  REQUIRE(p && p->width == 1000 && p->height == 1000);
  CHECK_EQ(At(*p, 500, 500), 0x336699u);
}

TEST(picture, AnythingElseIsNoPicture) {
  CHECK(!Picture::Decode("", 100));
  CHECK(!Picture::Decode("<html>Sign in</html>", 100));
  const std::string whole = Bitmap(64, 64, [](int, int) { return 0u; });
  CHECK(!Picture::Decode(whole.substr(0, 20), 100));
}
