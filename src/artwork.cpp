#include "artwork.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <unordered_map>
#include <vector>
#include "backdrop.h"
#include "motion.h"
#include "net.h"
#include "picture.h"
#include "server_music.h"

using Microsoft::WRL::ComPtr;

namespace som::artwork {
namespace {

struct Entry {
  enum class State { Loading, Ready, Failed } state = State::Loading;
  ComPtr<ID3D11ShaderResourceView> srv;
  double readyAt = 0;
  int lastUsed = 0;
  int width = 0, height = 0;
  std::vector<uint8_t> little; // only for one asked for by Little
  uint64_t request = 0; // which Load this is waiting for
  bool server = false;
};

constexpr int kTiers[] = {100, 200, 300, 400, 600, 1000}; // the sizes iTunes is asked for
constexpr int kTierCount = (int)std::size(kTiers);
// How many are kept, besides those on screen.
constexpr size_t kMaxWeb = 320, kMaxServer = 500;
constexpr double kFadeSeconds = 0.25;

ID3D11Device* g_device = nullptr;
std::unordered_map<std::string, Entry> g_cache;
Covers g_covers;
Web g_web;
uint64_t g_requests = 0;
int g_frame = 0;
bool g_animating = false;

bool Upload(Entry& e, const Picture& picture) {
  if (!g_device) return false;
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = (UINT)picture.width;
  desc.Height = (UINT)picture.height;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  const D3D11_SUBRESOURCE_DATA init{picture.rgba.data(), (UINT)picture.width * 4, 0};
  e.width = picture.width;
  e.height = picture.height;
  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(g_device->CreateTexture2D(&desc, &init, &texture))) return false;
  return SUCCEEDED(g_device->CreateShaderResourceView(texture.Get(), nullptr, &e.srv));
}

// Fetches and decodes a cover. Its entry may be gone, or be a newer one, by the time it arrives.
Task<void> Load(std::string key, std::string base, int size, uint64_t request, bool shrink) {
  std::optional<std::string> bytes = co_await Fetch(base, size);
  std::optional<Picture> picture;
  if (bytes) picture = co_await async::OnWorker([bytes = std::move(*bytes)] { return Picture::Decode(bytes, kTiers[kTierCount - 1]); });
  const auto it = g_cache.find(key);
  if (it == g_cache.end() || it->second.request != request) co_return;
  Entry& e = it->second;
  if (shrink && picture) e.little = Backdrop::Shrink(picture->rgba.data(), picture->width, picture->height);
  e.state = picture && (shrink || Upload(e, *picture)) ? Entry::State::Ready : Entry::State::Failed;
  e.readyAt = ImGui::GetTime();
}

// What a cover is remembered by: its address, or for one from the server its size and ID.
std::string Key(const std::string& base, int size) {
  return server_cover::Id(base).empty() ? Url(base, size) : std::to_string(size) + "/" + base;
}

Cover Shown(const Entry& e, float fade) {
  Cover c{(ImTextureID)(intptr_t)e.srv.Get(), fade};
  if (e.width > e.height && e.height > 0) {
    const float spare = (1 - (float)e.height / (float)e.width) / 2;
    c.uv0.x = spare;
    c.uv1.x = 1 - spare;
  } else if (e.width > 0) {
    const float spare = (1 - (float)e.width / (float)e.height) / 2;
    c.uv0.y = spare;
    c.uv1.y = 1 - spare;
  }
  return c;
}

// The entry for a cover, asked for now if it is wanted for the first time, or didn't arrive before and has
// come back into view.
Entry& Want(const std::string& key, const std::string& base, int size, bool shrink) {
  auto [it, inserted] = g_cache.try_emplace(key);
  Entry& e = it->second;
  const bool again = e.state == Entry::State::Failed && e.lastUsed < g_frame - 1;
  e.lastUsed = g_frame;
  if (inserted || again) {
    e.state = Entry::State::Loading;
    e.server = !server_cover::Id(base).empty();
    e.request = ++g_requests;
    Load(key, base, size, e.request, shrink);
  }
  return g_cache.at(key);
}

} // namespace

void Init(ID3D11Device* device, Web web) {
  g_device = device;
  g_web = web ? std::move(web) : [](std::string url) -> Task<std::optional<std::string>> {
    net::Response answer = co_await net::Fetch(net::Client::General, {std::move(url)});
    if (answer.status != 200) co_return std::nullopt;
    co_return std::move(answer.body);
  };
}

void SetCovers(Covers covers) { g_covers = std::move(covers); }

Task<std::optional<std::string>> Fetch(std::string artwork, int size) {
  if (const std::string cover = server_cover::Id(artwork); !cover.empty()) {
    if (!g_covers) co_return std::nullopt;
    co_return co_await g_covers(cover, size);
  }
  co_return co_await g_web(Url(artwork, size));
}

void ForgetCovers() {
  std::erase_if(g_cache, [](const auto& item) { return item.second.server; });
}

void BeginFrame() {
  ++g_frame;
  g_animating = false;
  // Drop the least recently drawn that are not on screen.
  for (const bool server : {false, true}) {
    const size_t most = server ? kMaxServer : kMaxWeb;
    size_t kept = std::count_if(g_cache.begin(), g_cache.end(), [&](const auto& item) { return item.second.server == server; });
    if (kept <= most) continue;
    std::vector<std::pair<int, std::string>> old;
    for (const auto& [key, e] : g_cache)
      if (e.server == server && e.state != Entry::State::Loading && e.lastUsed < g_frame - 2) old.emplace_back(e.lastUsed, key);
    std::sort(old.begin(), old.end());
    for (size_t i = 0; i < old.size() && kept > most * 3 / 4; ++i, --kept) g_cache.erase(old[i].second);
  }
}

void Shutdown() {
  g_cache.clear();
  g_covers = nullptr;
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

Cover Get(const std::string& base, float px) {
  if (base.empty() || !g_device) return {};
  const int size = PixelSize(px);
  const Entry& e = Want(Key(base, size), base, size, false);
  if (e.state == Entry::State::Ready) {
    // A cover from the server appears at once; one from the web fades in.
    const float f = e.server ? 1.0f : motion::EaseOut((float)((ImGui::GetTime() - e.readyAt) / kFadeSeconds));
    if (f < 1.0f) g_animating = true;
    return Shown(e, f);
  }
  // Until it arrives, any other size of the same artwork will do.
  for (int i = kTierCount - 1; i >= 0; --i) {
    if (kTiers[i] == size) continue;
    auto alt = g_cache.find(Key(base, kTiers[i]));
    if (alt != g_cache.end() && alt->second.state == Entry::State::Ready) {
      alt->second.lastUsed = g_frame;
      return Shown(alt->second, 1);
    }
  }
  return {};
}

const std::vector<uint8_t>* Little(const std::string& base) {
  if (base.empty() || !g_device) return nullptr;
  constexpr int kSize = 200;
  const Entry& e = Want("little/" + Key(base, kSize), base, kSize, true);
  return e.state == Entry::State::Ready ? &e.little : nullptr;
}

bool Animating() { return g_animating; }

} // namespace som::artwork
