// Draws som's words, symbols and effects onto sheets to look at:
//   som_look_sheet <folder> [scale]
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include "backdrop.h"
#include "genre.h"
#include "look.h"
#include "offscreen.h"
#include "seersucker.h"
#include "smoke.h"
#include "type.h"

using namespace som;

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) return std::puts("som_look_sheet <folder> [scale]"), 1;
  const std::wstring folder = std::wstring(argv[1]) + L"\\";
  const float s = argc > 2 ? (float)_wtof(argv[2]) : 1;
  const std::wstring at = L"@" + std::to_wstring((int)(s * 100)) + L".png";
  const auto P = [&](float v) { return v * s; };
  {
    offscreen::Screen screen((int)P(1000), (int)P(760), s);
    screen.Frame([&] {
      ImDrawList* dl = ImGui::GetBackgroundDrawList();
      const type::Weight weights[] = {type::Weight::Regular, type::Weight::Semibold};
      int i = 0;
      for (int icon = 0; icon < (int)type::Icon::Count; ++icon, ++i) {
        const float x = 30 + (i % 14) * 70.0f, y = 34 + (i / 14) * 96.0f;
        type::Symbol(dl, (type::Icon)icon, {P(x), P(y)}, P(34), look::Ink(1), weights[0]);
        type::Symbol(dl, (type::Icon)icon, {P(x - 14), P(y + 38)}, P(14), look::Ink(0.93f), weights[0]);
        type::Symbol(dl, (type::Icon)icon, {P(x + 14), P(y + 38)}, P(17), look::Ink(0.93f), weights[1]);
      }
      type::Logotype(dl, {P(24), P(540)}, P(34), look::Ink(1));
      type::Logotype(dl, {P(140), P(500)}, P(120), look::Ink(1));
    });
    screen.Read().Save(folder + L"symbols" + at);
  }
  {
    offscreen::Screen screen((int)P(1000), (int)P(900), s);
    screen.Frame([&] {
      ImDrawList* dl = ImGui::GetBackgroundDrawList();
      float y = 16;
      const auto line = [&](std::string_view text, type::Style style, float width = 960, float blur = 0, float alpha = 1) {
        style.size = P(style.size);
        const ImVec2 took = type::Draw(dl, {P(20), P(y)}, look::Ink(alpha), text, style, P(width), P(blur));
        dl->AddRect({P(20), P(y)}, {P(20) + took.x, P(y) + took.y}, look::Hex(0xFF3796, 0.25f));
        y += took.y / s + 6;
      };
      line("Good evening — Page title 30 bold", {.size = 30, .weight = type::Weight::Bold});
      line("Recently played on your server, 22 bold", {.size = 22, .weight = type::Weight::Bold});
      line("Song title, 13 medium. AV To Wa fi 0123456789", {.size = 13, .weight = type::Weight::Medium});
      line("Artist · Album · 3:45, 12 regular, at .564", {.size = 12}, 960, 0, 0.564f);
      line("0:11 1:11 4:44 in figures of one width", {.size = 11, .digits = true});
      line("0:11 1:11 4:44 in figures as they come", {.size = 11});
      line("TRACKED CAPTION", {.size = 11, .weight = type::Weight::Medium, .tracking = P(11 * 0.11f)}, 960, 0, 0.42f);
      line("AB2C-D3EF monospaced", {.size = 15, .mono = true});
      line("A title that is much too long for the room it has been given here", {.size = 15, .weight = type::Weight::Semibold}, 260);
      line("A description that takes two lines at the most, and which goes on for a good deal longer than that, so it ends in three dots", {.size = 13, .lines = 2}, 300);
      line("宇多田ヒカル – 初恋 ・ 아이유 밤편지 ・ 周杰倫 青花瓷", {.size = 17, .weight = type::Weight::Semibold});
      line("Кино – Группа крови · Μίκης Θεοδωράκης · Sigur Rós – Hoppípolla", {.size = 17});
      line("فيروز – نسم علينا الهوى", {.size = 17});
      line("עידן רייכל · लता मंगेशकर – लग जा गले · ไอซ์ ศรัณยู", {.size = 17});
      line("™ ∞ ♪ − … • ‘’ “” ★ 🎵 ❤️", {.size = 17});
      line("فيروز – نسم علينا الهوى, a very long mixture of text that has to be cut", {.size = 15}, 220);
      line("I was walking down the line, and I kept my eyes wide open", {.size = 34, .weight = type::Weight::Bold, .lines = 0}, 620);
      line("I was walking down the line, blurred by 2", {.size = 24, .weight = type::Weight::Bold, .lines = 0}, 960, 2, 0.6f);
      line("I was walking down the line, blurred by 5", {.size = 24, .weight = type::Weight::Bold, .lines = 0}, 960, 5, 0.6f);
      type::Style centre{.size = P(13), .lines = 2, .align = type::Align::Center};
      type::Draw(dl, {P(640), P(20)}, look::Ink(1), "Centred over two lines, as in an empty page's note", centre, P(200));
      centre.align = type::Align::Right;
      centre.lines = 1;
      type::Draw(dl, {P(640), P(70)}, look::Ink(1), "Right 3:45", centre, P(200));
    });
    screen.Read().Save(folder + L"words" + at);
  }
  {
    offscreen::Screen screen((int)P(1180), (int)P(780), s);
    Smoke smoke;
    std::vector<std::unique_ptr<Seersucker>> cards;
    for (const char* name : {"Pop", "Rock", "Jazz", "Electronic", "K-Pop"}) cards.push_back(std::make_unique<Seersucker>(SeersuckerPalette::ForGenre(name), SeersuckerPalette::Phase(name)));
    std::vector<uint8_t> cover(300 * 300 * 4, 255);
    for (int y = 0; y < 300; ++y)
      for (int x = 0; x < 300; ++x) {
        uint8_t* p = &cover[(size_t)(y * 300 + x) * 4];
        p[0] = (uint8_t)(x * 255 / 299);
        p[1] = (uint8_t)((x / 50 + y / 50) % 2 * 180);
        p[2] = (uint8_t)(255 - y * 255 / 299);
      }
    const auto little = Backdrop::Shrink(cover.data(), 300, 300);
    Backdrop backdrop;
    const look::Accent& accent = look::AccentNamed("purple");
    smoke.palette = Smoke::Palette::Around({((accent.rgb >> 16) & 255) / 255.0f, ((accent.rgb >> 8) & 255) / 255.0f, (accent.rgb & 255) / 255.0f}, {12 / 255.0f, 12 / 255.0f, 16 / 255.0f});
    for (int i = 0; i < 3; ++i)
      screen.Frame([&] {
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        smoke.Draw(dl, {P(230), 0}, {P(1180), P(780)}, s, screen.time, false);
        dl->AddRectFilled({0, 0}, {P(230), P(780)}, look::kSidebar);
        float x = 250;
        for (auto& card : cards) {
          card->Draw(dl, {P(x), P(420)}, {P(x + 180), P(420 + 100)}, P(16), s, screen.time, false);
          x += 184;
        }
        backdrop.Draw(dl, {P(250), P(540)}, {P(610), P(770)}, s * 0.3f, "cover", little);
        type::Shadow(dl, {P(700), P(560)}, {P(860), P(720)}, P(10), P(30), P(16), look::Black(0.5f));
        dl->AddRectFilled({P(700), P(560)}, {P(860), P(720)}, look::kSurface2, P(10));
        type::Shadow(dl, {P(290), P(330)}, {P(1120), P(394)}, P(16), P(12), P(4), look::Black(0.35f));
        gpu::Glass(dl, 1, {P(290), P(330)}, {P(1120), P(394)}, P(16), P(30), 1.8f, look::Hex(0x1E1E24, 0.55f));
        dl->AddRect({P(290), P(330)}, {P(1120), P(394)}, look::Ink(0.08f), P(16));
      });
    screen.Read().Save(folder + L"effects" + at);
  }
  return 0;
}
