#include "artwork.h"
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <vector>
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

constexpr int kTiers[] = {120, 300, 600};
constexpr size_t kMaxTextures = 320;
constexpr double kFadeSeconds = 0.28;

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
  const size_t at = base.rfind("100x100bb");
  if (at == std::string::npos) return base;
  const std::string s = std::to_string(size);
  return base.substr(0, at) + s + "x" + s + "bb" + base.substr(at + 9);
}

ImTextureID Get(const std::string& base, float px, float* fade) {
  if (fade) *fade = 1.0f;
  if (base.empty() || !g_device) return 0;
  int tier = 0;
  while (tier < 2 && px > kTiers[tier] * 1.1f) ++tier;

  const std::string url = Url(base, kTiers[tier]);
  auto [it, inserted] = g_cache.try_emplace(url);
  Entry& e = it->second;
  e.lastUsed = g_frame;
  if (inserted) Request(url);
  if (e.state == Entry::State::Ready) {
    const float f = (float)std::clamp((ImGui::GetTime() - e.readyAt) / kFadeSeconds, 0.0, 1.0);
    if (f < 1.0f) g_animating = true;
    if (fade) *fade = f;
    return Texture(e);
  }
  // Until it arrives, any other size of the same artwork will do.
  for (int other = 2; other >= 0; --other) {
    if (other == tier) continue;
    auto alt = g_cache.find(Url(base, kTiers[other]));
    if (alt != g_cache.end() && alt->second.state == Entry::State::Ready) {
      alt->second.lastUsed = g_frame;
      return Texture(alt->second);
    }
  }
  return 0;
}

bool Animating() { return g_animating; }

} // namespace som::artwork
