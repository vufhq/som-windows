#define IMGUI_DEFINE_MATH_OPERATORS
#include "type.h"
#include <windows.h>
#include <d2d1_3.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>
#include "gpu.h"
#include "icons.h"
#include "util.h"

namespace som::type {
namespace {

using Microsoft::WRL::ComPtr;

constexpr int kPageWidth = 2048, kPageHeight = 1024, kMaxPages = 4;
// San Francisco's lines, by their size.
constexpr float kLine = 1.193f, kAscent = 0.952f;

struct Shelf { int y, height, used; };
struct Page {
  gpu::Texture texture;
  std::vector<Shelf> shelves;
  int filled = 0;         // from the top
  unsigned made = 0;      // pieces hold the number of the page they are on, and a page that is reused gets a new one
};
// Where a piece ended up.
struct Spot {
  unsigned page = 0;
  ImTextureID texture{};
  ImVec2 uv0, uv1;
  int width = 0, height = 0;
};
// Something drawn once. `offset` is where its picture goes from where it is asked for.
struct Piece {
  Spot spot;
  ImVec2 size, offset;
  ComPtr<IDWriteTextLayout> layout;
  unsigned frame = 0;
  bool cut = false; // there are more lines than it may have
};

struct KeyView {
  std::string_view text;
  int kind, a, b, c, d;
  bool operator==(const KeyView&) const = default;
};
struct Key {
  std::string text;
  int kind, a, b, c, d;
  KeyView View() const { return {text, kind, a, b, c, d}; }
};
struct Hash {
  using is_transparent = void;
  size_t operator()(const KeyView& k) const {
    size_t h = std::hash<std::string_view>{}(k.text);
    for (const int v : {k.kind, k.a, k.b, k.c, k.d}) h = (h ^ (size_t)(unsigned)v) * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 29);
  }
  size_t operator()(const Key& k) const { return (*this)(k.View()); }
};
struct Equal {
  using is_transparent = void;
  static KeyView Of(const Key& k) { return k.View(); }
  static KeyView Of(const KeyView& k) { return k; }
  template <class A, class B> bool operator()(const A& a, const B& b) const { return Of(a) == Of(b); }
};

struct State {
  ComPtr<IDWriteFactory5> write;
  ComPtr<IDWriteFontCollection1> inter;
  ComPtr<IDWriteTypography> tabular;
  ComPtr<ID2D1Factory> d2d;
  ComPtr<IWICImagingFactory> wic;
  ComPtr<IWICBitmap> bitmap; // what Direct2D draws on
  ComPtr<ID2D1RenderTarget> target;
  ComPtr<ID2D1SolidColorBrush> white;
  ComPtr<ID2D1StrokeStyle> round;
  int bitmapWidth = 0, bitmapHeight = 0;
  std::wstring locale;
  std::map<std::tuple<int, int, bool>, ComPtr<IDWriteTextFormat>> formats;
  std::unordered_map<Key, Piece, Hash, Equal> pieces;
  std::vector<Page> pages;
  std::vector<gpu::Texture> retired[2]; // still drawn from by the frame under way
  unsigned made = 0, frame = 0;
};
std::unique_ptr<State> g;
std::vector<Said>* g_said = nullptr;

int Fixed(float v) { return (int)std::lround(std::min(v, 1e6f) * 64); }

template <class Make> Piece& Find(const KeyView& key, Make&& make) {
  auto at = g->pieces.find(key);
  if (at == g->pieces.end()) at = g->pieces.emplace(Key{std::string(key.text), key.kind, key.a, key.b, key.c, key.d}, make()).first;
  at->second.frame = g->frame;
  return at->second;
}

bool Here(const Spot& spot) {
  if (!spot.page) return false;
  for (const Page& page : g->pages)
    if (page.made == spot.page) return true;
  return false;
}

// Finds room for a picture (with a pixel around it) and puts it there. Straight alpha, blue first.
Spot Place(const std::vector<uint8_t>& pixels, int width, int height) {
  const int w = width + 2, h = height + 2;
  Page* page = nullptr;
  Shelf* shelf = nullptr;
  for (Page& p : g->pages) {
    if (w > p.texture.width) continue;
    for (Shelf& s : p.shelves)
      if (s.height >= h && s.height <= h * 3 / 2 + 4 && p.texture.width - s.used >= w && (!shelf || s.height < shelf->height)) { page = &p; shelf = &s; }
    if (!shelf && p.texture.height - p.filled >= h) {
      page = &p;
      p.shelves.push_back({p.filled, h, 0});
      p.filled += h;
      shelf = &p.shelves.back();
    }
    if (shelf) break;
  }
  if (!shelf) {
    if ((int)g->pages.size() >= kMaxPages) { // the oldest goes; what is still wanted is drawn again
      auto oldest = std::min_element(g->pages.begin(), g->pages.end(), [](const Page& a, const Page& b) { return a.made < b.made; });
      g->retired[0].push_back(std::move(oldest->texture));
      g->pages.erase(oldest);
    }
    Page& p = g->pages.emplace_back();
    p.texture = gpu::MakeTexture(std::max(kPageWidth, w), std::max(kPageHeight, h), DXGI_FORMAT_B8G8R8A8_UNORM);
    p.made = ++g->made;
    if (!p.texture) return {};
    p.shelves.push_back({0, h, 0});
    p.filled = h;
    page = &p;
    shelf = &p.shelves.back();
  }
  const int x = shelf->used + 1, y = shelf->y + 1;
  shelf->used += w;
  const D3D11_BOX box{(UINT)x, (UINT)y, 0, (UINT)(x + width), (UINT)(y + height), 1};
  gpu::Context()->UpdateSubresource(page->texture.texture.Get(), 0, &box, pixels.data(), (UINT)width * 4, 0);
  const ImVec2 size((float)page->texture.width, (float)page->texture.height);
  return {page->made, page->texture.Id(), ImVec2((float)x, (float)y) / size, ImVec2((float)(x + width), (float)(y + height)) / size, width, height};
}

// Runs `draw` on a clear bitmap and returns its corner, premultiplied.
template <class F> std::vector<uint8_t> Paint(int width, int height, F&& draw) {
  if (width > g->bitmapWidth || height > g->bitmapHeight) {
    g->bitmapWidth = std::max(width, std::max(g->bitmapWidth, 1024));
    g->bitmapHeight = std::max(height, std::max(g->bitmapHeight, 256));
    g->white.Reset();
    g->target.Reset();
    g->bitmap.Reset();
    g->wic->CreateBitmap((UINT)g->bitmapWidth, (UINT)g->bitmapHeight, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &g->bitmap);
    if (!g->bitmap) return g->bitmapWidth = g->bitmapHeight = 0, std::vector<uint8_t>{};
    const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    g->d2d->CreateWicBitmapRenderTarget(g->bitmap.Get(), properties, &g->target);
    if (!g->target) return g->bitmapWidth = g->bitmapHeight = 0, std::vector<uint8_t>{};
    g->target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    g->target->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &g->white);
  }
  ID2D1RenderTarget* target = g->target.Get();
  target->BeginDraw();
  target->SetTransform(D2D1::Matrix3x2F::Identity());
  target->PushAxisAlignedClip(D2D1::RectF(0, 0, (float)width, (float)height), D2D1_ANTIALIAS_MODE_ALIASED);
  target->Clear(D2D1::ColorF(0, 0, 0, 0));
  draw(target);
  target->SetTransform(D2D1::Matrix3x2F::Identity());
  target->PopAxisAlignedClip();
  std::vector<uint8_t> out((size_t)width * height * 4);
  if (FAILED(target->EndDraw())) return out;
  const WICRect rect{0, 0, width, height};
  g->bitmap->CopyPixels(&rect, (UINT)width * 4, (UINT)out.size(), out.data());
  return out;
}

// From premultiplied to straight alpha. Clear pixels turn white, so the edges of white letters stay white
// when they are drawn between pixels.
void Unmultiply(std::vector<uint8_t>& pixels) {
  for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
    const int a = pixels[i + 3];
    for (int c = 0; c < 3; ++c) pixels[i + c] = a ? (uint8_t)std::min(255, (pixels[i + c] * 255 + a / 2) / a) : 255;
  }
}

// Three box blurs, which come close to a gaussian and take as long whatever `sigma` is.
void BlurLine(float* line, float* other, int count, float sigma) {
  const float ideal = std::sqrt(12 * sigma * sigma / 3 + 1); // the width of each box
  int lower = (int)ideal;
  if (lower % 2 == 0) --lower;
  const int narrow = (int)std::lround((12 * sigma * sigma - 3 * lower * lower - 12 * lower - 9) / (-4 * lower - 4));
  for (int pass = 0; pass < 3; ++pass) {
    const int reach = ((pass < narrow ? lower : lower + 2) - 1) / 2;
    const float share = 1.0f / (2 * reach + 1);
    float sum = 0;
    for (int i = 0; i < std::min(reach, count); ++i) sum += line[i];
    for (int i = 0; i < count; ++i) {
      if (i + reach < count) sum += line[i + reach];
      if (i - reach - 1 >= 0) sum -= line[i - reach - 1];
      other[i] = sum * share;
    }
    std::copy(other, other + count, line);
  }
}
void Blur(std::vector<uint8_t>& pixels, int width, int height, float sigma) {
  std::vector<float> line((size_t)std::max(width, height)), other(line.size());
  for (int c = 0; c < 4; ++c) {
    for (int y = 0; y < height; ++y) {
      uint8_t* row = pixels.data() + (size_t)y * width * 4 + c;
      for (int x = 0; x < width; ++x) line[(size_t)x] = row[x * 4];
      BlurLine(line.data(), other.data(), width, sigma);
      for (int x = 0; x < width; ++x) row[x * 4] = (uint8_t)std::clamp(line[(size_t)x] + 0.5f, 0.0f, 255.0f);
    }
    for (int x = 0; x < width; ++x) {
      uint8_t* column = pixels.data() + (size_t)x * 4 + c;
      const size_t row = (size_t)width * 4;
      for (int y = 0; y < height; ++y) line[(size_t)y] = column[(size_t)y * row];
      BlurLine(line.data(), other.data(), height, sigma);
      for (int y = 0; y < height; ++y) column[(size_t)y * row] = (uint8_t)std::clamp(line[(size_t)y] + 0.5f, 0.0f, 255.0f);
    }
  }
}

void Quad(ImDrawList* dl, const Piece& piece, ImVec2 at, ImU32 color) {
  if (!piece.spot.page) return;
  const ImVec2 min = at + piece.offset;
  dl->AddImage(piece.spot.texture, min, min + ImVec2((float)piece.spot.width, (float)piece.spot.height), piece.spot.uv0, piece.spot.uv1, color);
}

// --- Text ---

IDWriteTextFormat* Format(const Style& style) {
  ComPtr<IDWriteTextFormat>& format = g->formats[{Fixed(style.size), (int)style.weight, style.mono}];
  if (format) return format.Get();
  const auto weight = (DWRITE_FONT_WEIGHT)style.weight;
  const wchar_t* family = style.mono ? L"Consolas" : g->inter ? L"Inter" : L"Segoe UI";
  g->write->CreateTextFormat(family, style.mono ? nullptr : g->inter.Get(), weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, style.size, g->locale.c_str(), &format);
  return format.Get();
}

// Whether the first letter with a direction reads right to left.
bool RightToLeft(const std::wstring& text) {
  std::vector<WORD> types(text.size());
  if (text.empty() || !GetStringTypeW(CT_CTYPE2, text.data(), (int)text.size(), types.data())) return false;
  for (const WORD type : types) {
    if (type == C2_LEFTTORIGHT) return false;
    if (type == C2_RIGHTTOLEFT) return true;
  }
  return false;
}

Piece LayOut(std::string_view text, const Style& style, float width) {
  Piece piece;
  const std::wstring wide = Widen(std::string(text));
  IDWriteTextFormat* format = Format(style);
  const float line = LineHeight(style) + style.lineSpacing;
  if (!format || FAILED(g->write->CreateTextLayout(wide.data(), (UINT32)wide.size(), format, std::min(width, 1e6f), style.lines ? line * style.lines - style.lineSpacing + 0.5f : 1e6f, &piece.layout))) return piece;
  IDWriteTextLayout* layout = piece.layout.Get();
  const DWRITE_TEXT_RANGE all{0, (UINT32)wide.size()};
  layout->SetWordWrapping(style.lines == 1 ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);
  layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, line, std::round(kAscent * style.size + (LineHeight(style) - kLine * style.size) / 2));
  const bool rtl = RightToLeft(wide);
  if (rtl) layout->SetReadingDirection(DWRITE_READING_DIRECTION_RIGHT_TO_LEFT);
  layout->SetTextAlignment(style.align == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER : (style.align == Align::Right) != rtl ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
  if (style.lines && width < 1e6f) {
    ComPtr<IDWriteInlineObject> ellipsis;
    g->write->CreateEllipsisTrimmingSign(format, &ellipsis);
    const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    layout->SetTrimming(&trimming, ellipsis.Get());
  }
  if (style.digits) layout->SetTypography(g->tabular.Get(), all);
  if (style.tracking != 0) {
    ComPtr<IDWriteTextLayout1> spaced;
    if (SUCCEEDED(piece.layout.As(&spaced))) spaced->SetCharacterSpacing(0, style.tracking, 0, all);
  }
  DWRITE_TEXT_METRICS metrics{};
  layout->GetMetrics(&metrics);
  const UINT32 lines = style.lines ? std::min<UINT32>(metrics.lineCount, (UINT32)style.lines) : metrics.lineCount;
  piece.cut = metrics.lineCount > lines;
  piece.size = {std::min(std::ceil((style.lines == 1 ? metrics.widthIncludingTrailingWhitespace : metrics.width) - 0.01f), width), std::max(1u, lines) * line - style.lineSpacing};
  return piece;
}

int Kind(const Style& style) { return (int)style.weight << 8 | (int)style.align << 4 | style.digits << 2 | style.mono << 1 | 1; }
KeyView TextKey(std::string_view text, const Style& style, float width, float blur) {
  return {text, Kind(style), Fixed(style.size), Fixed(width), style.lines << 16 ^ Fixed(style.lineSpacing), Fixed(style.tracking) << 12 ^ Fixed(blur)};
}

// A line that fits needs no width of its own, so it is drawn once however wide its place is.
Piece& Text(std::string_view text, const Style& style, float width, float blur, bool& fits) {
  Style plain = style;
  plain.align = Align::Left;
  Piece& whole = Find(TextKey(text, plain, FLT_MAX, blur), [&] { return LayOut(text, plain, FLT_MAX); });
  fits = whole.size.x <= width + 0.01f && (style.lines == 1 || text.find('\n') == text.npos);
  if (fits) return whole;
  width = std::floor(width);
  return Find(TextKey(text, style, width, blur), [&] { return LayOut(text, style, width); });
}

void Render(Piece& piece, float blur, bool trimmed) {
  if (!piece.layout) return;
  DWRITE_OVERHANG_METRICS over{}; // of the layout's box, which may be much larger than the text
  piece.layout->GetOverhangMetrics(&over);
  const float boxWidth = piece.layout->GetMaxWidth(), boxHeight = piece.layout->GetMaxHeight();
  const float left = std::max(0.0f, over.left), top = std::max(0.0f, over.top);
  const float right = std::max(piece.size.x, std::min(boxWidth + over.right, piece.size.x + 200)), bottom = std::max(piece.size.y, std::min(boxHeight + over.bottom, piece.size.y + 200));
  const int pad = 1 + (int)std::ceil(blur * 3);
  const int originX = (int)std::ceil(left) + pad, originY = (int)std::ceil(top) + pad;
  const int width = originX + (int)std::ceil(right) + pad, height = originY + (int)std::ceil(bottom) + pad;
  auto pixels = Paint(width, height, [&](ID2D1RenderTarget* target) {
    target->DrawTextLayout(D2D1::Point2F((float)originX, (float)originY), piece.layout.Get(), g->white.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT | (trimmed ? D2D1_DRAW_TEXT_OPTIONS_CLIP : D2D1_DRAW_TEXT_OPTIONS_NONE));
  });
  if (pixels.empty()) return;
  if (blur > 0) Blur(pixels, width, height, blur);
  Unmultiply(pixels);
  piece.spot = Place(pixels, width, height);
  piece.offset = {-(float)originX, -(float)originY};
  piece.layout.Reset();
}

// --- Symbols ---

// Reads an SVG path. Only what icons.cpp writes: no smooth curves.
void Trace(ID2D1GeometrySink* sink, std::string_view d) {
  size_t at = 0;
  const auto skip = [&] { while (at < d.size() && (d[at] == ' ' || d[at] == ',')) ++at; };
  const auto number = [&] {
    skip();
    size_t end = at;
    while (end < d.size() && (isdigit((unsigned char)d[end]) || d[end] == '.' || (d[end] == '-' && end == at))) ++end;
    const float v = std::strtof(std::string(d.substr(at, end - at)).c_str(), nullptr);
    at = end;
    return v;
  };
  D2D1_POINT_2F now{}, start{};
  bool open = false;
  char command = 0;
  for (skip(); at < d.size(); skip()) {
    if (isalpha((unsigned char)d[at])) command = d[at++];
    const bool relative = islower((unsigned char)command) != 0;
    const auto point = [&] {
      const float x = number(), y = number();
      return relative ? D2D1::Point2F(now.x + x, now.y + y) : D2D1::Point2F(x, y);
    };
    switch (toupper(command)) {
    case 'M':
      if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
      now = start = point();
      sink->BeginFigure(now, D2D1_FIGURE_BEGIN_FILLED);
      open = true;
      command = relative ? 'l' : 'L';
      break;
    case 'L': sink->AddLine(now = point()); break;
    case 'H': { const float x = number(); now.x = relative ? now.x + x : x; sink->AddLine(now); break; }
    case 'V': { const float y = number(); now.y = relative ? now.y + y : y; sink->AddLine(now); break; }
    case 'C': { const auto a = point(), b = point(), c = point(); sink->AddBezier({a, b, c}); now = c; break; }
    case 'Q': { const auto a = point(), b = point(); sink->AddQuadraticBezier({a, b}); now = b; break; }
    case 'A': {
      const float rx = number(), ry = number(), angle = number();
      const bool large = number() != 0, clockwise = number() != 0;
      now = point();
      sink->AddArc({now, {rx, ry}, angle, clockwise ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL});
      break;
    }
    case 'Z':
      sink->EndFigure(D2D1_FIGURE_END_CLOSED);
      open = false;
      now = start;
      break;
    default: return;
    }
  }
  if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
}

ComPtr<ID2D1PathGeometry> Shape(std::string_view path) {
  ComPtr<ID2D1PathGeometry> shape;
  ComPtr<ID2D1GeometrySink> sink;
  g->d2d->CreatePathGeometry(&shape);
  shape->Open(&sink);
  sink->SetFillMode(D2D1_FILL_MODE_WINDING);
  Trace(sink.Get(), path);
  sink->Close();
  return shape;
}

// The width of a symbol's lines, in hundredths of its size.
float LineWidth(Weight weight) {
  switch (weight) {
  case Weight::Regular: return 8.8f;
  case Weight::Medium: return 10;
  case Weight::Semibold: return 11.5f;
  case Weight::Bold: return 13;
  case Weight::Heavy: return 15;
  }
  return 8.8f;
}

Piece DrawSymbol(Icon icon, float size, Weight weight) {
  Piece piece;
  // An odd number of pixels, so that a symbol's own middle is the middle of a pixel, or an even one when it is drawn between two.
  const int box = (int)std::ceil(size * 1.4f) / 2 * 2 + 2;
  const float line = LineWidth(weight);
  std::vector<uint8_t> shape((size_t)box * box);
  const auto place = D2D1::Matrix3x2F::Scale(size / 100, size / 100) * D2D1::Matrix3x2F::Translation(box / 2.0f, box / 2.0f);
  for (const icons::Op& op : icons::Ops(icon)) {
    const auto path = Shape(op.path);
    const bool cut = op.kind == icons::Op::Erase || op.kind == icons::Op::EraseFill;
    const auto pixels = Paint(box, box, [&](ID2D1RenderTarget* target) {
      target->SetTransform(place);
      if (op.kind == icons::Op::Fill || op.kind == icons::Op::EraseFill) target->FillGeometry(path.Get(), g->white.Get());
      const float width = op.kind == icons::Op::Fill ? op.round * 2 : op.kind == icons::Op::EraseFill ? 0 : op.width * line;
      if (width > 0) target->DrawGeometry(path.Get(), g->white.Get(), width, g->round.Get());
    });
    if (pixels.empty()) return piece;
    for (size_t i = 0; i < shape.size(); ++i) {
      const int a = pixels[i * 4 + 3], now = shape[i];
      shape[i] = (uint8_t)(cut ? now * (255 - a) / 255 : now + (255 - now) * a / 255);
    }
  }
  std::vector<uint8_t> pixels(shape.size() * 4, 255);
  for (size_t i = 0; i < shape.size(); ++i) pixels[i * 4 + 3] = shape[i];
  piece.spot = Place(pixels, box, box);
  piece.offset = {-box / 2.0f, -box / 2.0f};
  return piece;
}

Piece DrawLogotype(float size) {
  Piece piece;
  ComPtr<IDWriteFont> font;
  ComPtr<IDWriteFontFace> face;
  ComPtr<IDWriteFontFamily> family;
  ComPtr<IDWriteFontCollection> system;
  UINT32 index = 0;
  BOOL exists = FALSE;
  IDWriteFontCollection* fonts = g->inter.Get();
  if (!fonts) {
    g->write->GetSystemFontCollection(&system);
    fonts = system.Get();
  }
  fonts->FindFamilyName(g->inter ? L"Inter" : L"Segoe UI", &index, &exists);
  if (!exists || FAILED(fonts->GetFontFamily(index, &family)) || FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_EXTRA_BOLD, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font)) ||
      FAILED(font->CreateFontFace(&face)))
    return piece;
  const UINT32 letters[] = {'s', 'o', 'm'};
  UINT16 glyphs[3];
  DWRITE_GLYPH_METRICS metrics[3];
  DWRITE_FONT_METRICS em;
  face->GetGlyphIndices(letters, 3, glyphs);
  face->GetDesignGlyphMetrics(glyphs, 3, metrics);
  face->GetMetrics(&em);
  float advances[3], width = 0;
  for (int i = 0; i < 3; ++i) width += advances[i] = metrics[i].advanceWidth * size / em.designUnitsPerEm - 0.035f * size;
  Style style;
  style.size = size;
  const float height = LineHeight(style);
  const int w = (int)std::ceil(width) + 4, h = (int)height + 2;
  // Each letter is drawn large, softened and made sharp again, which turns its corners; then brought down
  // to size. One at a time, or neighbours would run together.
  constexpr int kLarge = 6;
  std::vector<uint8_t> pixels((size_t)w * h * 4, 255);
  for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 0;
  float x0 = 1;
  for (int letter = 0; letter < 3; x0 += advances[letter++]) {
    ComPtr<ID2D1PathGeometry> outline;
    ComPtr<ID2D1GeometrySink> sink;
    g->d2d->CreatePathGeometry(&outline);
    outline->Open(&sink);
    face->GetGlyphRunOutline(size, &glyphs[letter], nullptr, nullptr, 1, FALSE, FALSE, sink.Get());
    sink->Close();
    auto large = Paint(w * kLarge, h * kLarge, [&](ID2D1RenderTarget* target) {
      target->SetTransform(D2D1::Matrix3x2F::Translation(x0, 1 + std::round(kAscent * size)) * D2D1::Matrix3x2F::Scale((float)kLarge, (float)kLarge));
      target->FillGeometry(outline.Get(), g->white.Get());
    });
    if (large.empty()) return piece;
    Blur(large, w * kLarge, h * kLarge, 0.03f * size * kLarge);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        int inside = 0;
        for (int j = 0; j < kLarge; ++j)
          for (int i = 0; i < kLarge; ++i) inside += large[((size_t)(y * kLarge + j) * w * kLarge + x * kLarge + i) * 4 + 3] >= 128;
        uint8_t& alpha = pixels[((size_t)y * w + x) * 4 + 3];
        alpha = (uint8_t)std::min(255, alpha + inside * 255 / (kLarge * kLarge));
      }
  }
  piece.spot = Place(pixels, w, h);
  piece.offset = {-1, -1};
  piece.size = {std::ceil(width), height};
  return piece;
}

} // namespace

void Init(const std::wstring& fonts) {
  g = std::make_unique<State>();
  wchar_t locale[LOCALE_NAME_MAX_LENGTH] = L"en-US";
  GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);
  g->locale = locale;
  DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory5), &g->write);
  D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, g->d2d.GetAddressOf());
  CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g->wic));
  if (!g->write || !g->d2d || !g->wic) { g.reset(); return; }
  D2D1_STROKE_STYLE_PROPERTIES round = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
  g->d2d->CreateStrokeStyle(round, nullptr, 0, &g->round);
  g->write->CreateTypography(&g->tabular);
  g->tabular->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
  g->tabular->AddFontFeature({DWRITE_FONT_FEATURE_TAG_KERNING, 1});

  ComPtr<IDWriteFontSetBuilder1> builder;
  ComPtr<IDWriteFontSet> set;
  g->write->CreateFontSetBuilder(&builder);
  bool any = false;
  for (const wchar_t* name : {L"Inter-Regular.ttf", L"Inter-Medium.ttf", L"Inter-SemiBold.ttf", L"Inter-Bold.ttf", L"Inter-ExtraBold.ttf"}) {
    ComPtr<IDWriteFontFile> file;
    if (SUCCEEDED(g->write->CreateFontFileReference((fonts + L"\\" + name).c_str(), nullptr, &file)) && SUCCEEDED(builder->AddFontFile(file.Get()))) any = true;
  }
  if (any && SUCCEEDED(builder->CreateFontSet(&set))) g->write->CreateFontCollectionFromFontSet(set.Get(), &g->inter);
}

void Shutdown() { g.reset(); }

void BeginFrame() {
  if (!g) return;
  ++g->frame;
  g->retired[1] = std::move(g->retired[0]);
  g->retired[0].clear();
  if (g->pieces.size() > 6000) std::erase_if(g->pieces, [](const auto& p) { return g->frame - p.second.frame > 600; });
}

float LineHeight(const Style& style) { return std::ceil(kLine * style.size - 0.01f); }

ImVec2 Measure(std::string_view text, const Style& style, float width) {
  if (!g || text.empty()) return {0, LineHeight(style)};
  bool fits;
  return Text(text, style, width, 0, fits).size;
}

ImVec2 Draw(ImDrawList* dl, ImVec2 at, ImU32 color, std::string_view text, const Style& style, float width, float blur) {
  if (!g || text.empty()) return {0, LineHeight(style)};
  bool fits;
  Piece& piece = Text(text, style, width, blur, fits);
  if (fits && width < FLT_MAX && style.align != Align::Left) at.x += (width - piece.size.x) * (style.align == Align::Center ? 0.5f : 1);
  at = {std::round(at.x), std::round(at.y)};
  const ImVec2 clipMin = dl->GetClipRectMin(), clipMax = dl->GetClipRectMax();
  const float reach = 16 + blur * 3;
  if ((color >> IM_COL32_A_SHIFT) != 0 && at.x - reach < clipMax.x && at.y - reach < clipMax.y && at.x + piece.size.x + reach > clipMin.x && at.y + piece.size.y + reach > clipMin.y) {
    if (!Here(piece.spot)) {
      if (!piece.layout) { // its picture was thrown out
        Style plain = style;
        plain.align = Align::Left;
        piece = fits ? LayOut(text, plain, FLT_MAX) : LayOut(text, style, std::floor(width));
        piece.frame = g->frame;
      }
      Render(piece, blur, !fits && style.lines > 1);
    }
    Quad(dl, piece, at, color);
    if (g_said) g_said->push_back({std::string(text), at, piece.size, color, !fits && (style.lines == 1 || piece.cut)});
  }
  return piece.size;
}

void Symbol(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 color, Weight weight) {
  if (!g || size <= 0 || (color >> IM_COL32_A_SHIFT) == 0) return;
  Piece& piece = Find({"", 2, (int)icon, Fixed(size), (int)weight, 0}, [&] { return DrawSymbol(icon, size, weight); });
  if (!Here(piece.spot)) piece = DrawSymbol(icon, size, weight);
  piece.frame = g->frame;
  Quad(dl, piece, {std::round(center.x), std::round(center.y)}, color);
}

ImVec2 Logotype(ImDrawList* dl, ImVec2 at, float size, ImU32 color) {
  if (!g) return {};
  Piece& piece = Find({"", 4, Fixed(size), 0, 0, 0}, [&] { return DrawLogotype(size); });
  if (!Here(piece.spot)) piece = DrawLogotype(size);
  piece.frame = g->frame;
  Quad(dl, piece, {std::round(at.x), std::round(at.y)}, color);
  return piece.size;
}

void Shadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float radius, float offsetY, ImU32 color) {
  const float width = max.x - min.x, height = max.y - min.y;
  if (!g || width < 1 || height < 1 || radius <= 0) return;
  // It is all soft, so it is worked out small and stretched.
  const float scale = std::max(1.0f, radius / 4), sigma = radius / scale;
  const int margin = (int)std::ceil(sigma * 3) + 1;
  const int w = (int)std::ceil(width / scale) + margin * 2, h = (int)std::ceil(height / scale) + margin * 2;
  const auto make = [&] {
    Piece piece;
    auto pixels = Paint(w, h, [&](ID2D1RenderTarget* target) {
      const float r = rounding / scale;
      target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF((float)margin, (float)margin, margin + width / scale, margin + height / scale), r, r), g->white.Get());
    });
    if (pixels.empty()) return piece;
    Blur(pixels, w, h, sigma);
    Unmultiply(pixels);
    piece.spot = Place(pixels, w, h);
    return piece;
  };
  Piece& piece = Find({"", 3, Fixed(width), Fixed(height), Fixed(rounding), Fixed(radius)}, make);
  if (!Here(piece.spot)) piece = make();
  piece.frame = g->frame;
  if (!piece.spot.page) return;
  const ImVec2 from = min + ImVec2(-margin * scale, offsetY - margin * scale);
  dl->AddImage(piece.spot.texture, from, from + ImVec2(w * scale, h * scale), piece.spot.uv0, piece.spot.uv1, color);
}

void Listen(std::vector<Said>* into) { g_said = into; }
int Pages() { return g ? (int)g->pages.size() : 0; }

} // namespace som::type
