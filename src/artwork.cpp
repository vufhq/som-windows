#include "artwork.h"
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <unordered_map>
#include <vector>
#include "motion.h"
#include "net.h"

using Microsoft::WRL::ComPtr;

namespace som::artwork {
namespace {

struct Entry {
  enum class State { Loading, Ready, Failed } state = State::Loading;
  ID3D11ShaderResourceView* srv = nullptr;
  double readyAt = 0;
  int lastUsed = 0;
};

constexpr int kTiers[] = {100, 200, 300, 400, 600, 1000}; // the sizes iTunes is asked for
constexpr int kTierCount = (int)std::size(kTiers);
constexpr size_t kMaxTextures = 320;
constexpr double kFadeSeconds = 0.25;

ID3D11Device* g_device = nullptr;
std::unordered_map<std::string, Entry> g_cache;
int g_frame = 0;
bool g_animating = false;

// Worker thread: JPEG/PNG bytes -> straight RGBA, prefixed with width and height.
void Decode(net::Response& r) {
  if (r.status != 200 || r.body.empty()) { r.body.clear(); return; }
  std::string pixels;
  {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(r.body.data()), (DWORD)r.body.size())) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
        FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0 || w > 2048 || h > 2048) {
      r.body.clear();
      return;
    }
    pixels.assign(8 + (size_t)w * h * 4, '\0');
    std::memcpy(pixels.data(), &w, 4);
    std::memcpy(pixels.data() + 4, &h, 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, w * h * 4, reinterpret_cast<BYTE*>(pixels.data() + 8)))) {
      r.body.clear();
      return;
    }
  }
  r.body = std::move(pixels);
}

bool Upload(Entry& e, const std::string& data) {
  if (!g_device || data.size() < 8) return false;
  UINT w, h;
  std::memcpy(&w, data.data(), 4);
  std::memcpy(&h, data.data() + 4, 4);
  if (data.size() != 8 + (size_t)w * h * 4) return false;
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = w;
  desc.Height = h;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA init{data.data() + 8, w * 4, 0};
  ID3D11Texture2D* texture = nullptr;
  if (FAILED(g_device->CreateTexture2D(&desc, &init, &texture))) return false;
  const HRESULT hr = g_device->CreateShaderResourceView(texture, nullptr, &e.srv);
  texture->Release();
  return SUCCEEDED(hr);
}

void Request(const std::string& url) {
  net::Get(url, [url](net::Response& r) {
    auto it = g_cache.find(url);
    if (it == g_cache.end()) return;
    Entry& e = it->second;
    if (Upload(e, r.body)) {
      e.state = Entry::State::Ready;
      e.readyAt = ImGui::GetTime();
    } else {
      e.state = Entry::State::Failed;
    }
  }, Decode);
}

ImTextureID Texture(const Entry& e) { return (ImTextureID)(intptr_t)e.srv; }

} // namespace

void Init(ID3D11Device* device) { g_device = device; }

void BeginFrame() {
  ++g_frame;
  g_animating = false;
  if (g_cache.size() <= kMaxTextures) return;
  // Drop the least recently drawn textures that are not on screen.
  std::vector<std::pair<int, std::string>> old;
  for (auto& [url, e] : g_cache)
    if (e.state != Entry::State::Loading && e.lastUsed < g_frame - 2) old.emplace_back(e.lastUsed, url);
  std::sort(old.begin(), old.end());
  for (size_t i = 0; i < old.size() && g_cache.size() > kMaxTextures * 3 / 4; ++i) {
    auto it = g_cache.find(old[i].second);
    if (it->second.srv) it->second.srv->Release();
    g_cache.erase(it);
  }
}

void Shutdown() {
  for (auto& [url, e] : g_cache)
    if (e.srv) e.srv->Release();
  g_cache.clear();
  g_device = nullptr;
}

std::string Url(const std::string& base, int size) {
  // Every "/<digits>x<digits>bb" becomes the size wanted.
  const auto digits = [&](size_t& at) { const size_t from = at; while (at < base.size() && base[at] >= '0' && base[at] <= '9') ++at; return at > from; };
  std::string out;
  for (size_t i = 0; i < base.size();) {
    size_t at = i + 1;
    if (base[i] == '/' && digits(at) && at < base.size() && base[at] == 'x' && digits(++at) && base.compare(at, 2, "bb") == 0) {
      const std::string s = std::to_string(size);
      out += "/" + s + "x" + s + "bb";
      i = at + 2;
    } else out += base[i++];
  }
  return out;
}

int PixelSize(float px) {
  for (int step : kTiers) if (std::ceil(px) <= step) return step;
  return kTiers[kTierCount - 1];
}

ImTextureID Get(const std::string& base, float px, float* fade) {
  if (fade) *fade = 1.0f;
  if (base.empty() || !g_device) return 0;
  const int size = PixelSize(px);
  const std::string url = Url(base, size);
  auto [it, inserted] = g_cache.try_emplace(url);
  Entry& e = it->second;
  e.lastUsed = g_frame;
  if (inserted) Request(url);
  if (e.state == Entry::State::Ready) {
    const float f = motion::EaseOut((float)((ImGui::GetTime() - e.readyAt) / kFadeSeconds));
    if (f < 1.0f) g_animating = true;
    if (fade) *fade = f;
    return Texture(e);
  }
  // Until it arrives, any other size of the same artwork will do.
  for (int i = kTierCount - 1; i >= 0; --i) {
    if (kTiers[i] == size) continue;
    auto alt = g_cache.find(Url(base, kTiers[i]));
    if (alt != g_cache.end() && alt->second.state == Entry::State::Ready) {
      alt->second.lastUsed = g_frame;
      return Texture(alt->second);
    }
  }
  return 0;
}

bool Animating() { return g_animating; }

} // namespace som::artwork
