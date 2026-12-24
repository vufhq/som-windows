#define IMGUI_DEFINE_MATH_OPERATORS
#include "gpu.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>
#include "shaders/glass_blur.h"
#include "shaders/glass_shrink.h"
#include "shaders/screen_vertex.h"
#include "shaders/tone.h"

namespace som::gpu {
namespace {

struct Pane {
  Texture copy, little, blurred;
  int left = 0, top = 0;   // of what is copied from the window
  float radius = 0, saturation = 1;
  ImVec4 tint;
};

struct State {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  ComPtr<ID3D11VertexShader> screen;
  ComPtr<ID3D11PixelShader> shrink, blur, tone;
  ComPtr<ID3D11SamplerState> linear;
  ComPtr<ID3D11RasterizerState> raster, clipped;
  ComPtr<ID3D11BlendState> opaque;
  Constants glass, toned;
  std::unordered_map<int, Pane> panes;
  bool compute = false;
};
State g;

void SetPass(ID3D11PixelShader* shader, ID3D11Buffer* constants, ID3D11ShaderResourceView* source) {
  ID3D11DeviceContext* c = g.context.Get();
  c->IASetInputLayout(nullptr);
  c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  c->VSSetShader(g.screen.Get(), nullptr, 0);
  c->PSSetShader(shader, nullptr, 0);
  c->PSSetConstantBuffers(0, 1, &constants);
  c->PSSetShaderResources(0, 1, &source);
  c->PSSetSamplers(0, 1, g.linear.GetAddressOf());
  c->OMSetBlendState(g.opaque.Get(), nullptr, 0xFFFFFFFF);
  c->OMSetDepthStencilState(nullptr, 0);
}

// Copies what the window shows so far behind the pane, and blurs it.
void Render(Pane& pane) {
  ID3D11DeviceContext* c = g.context.Get();
  ComPtr<ID3D11RenderTargetView> window;
  c->OMGetRenderTargets(1, &window, nullptr);
  if (!window) return;
  ComPtr<ID3D11Resource> source;
  window->GetResource(&source);
  D3D11_TEXTURE2D_DESC desc;
  static_cast<ID3D11Texture2D*>(source.Get())->GetDesc(&desc);
  const D3D11_BOX box{(UINT)pane.left, (UINT)pane.top, 0, (UINT)std::min<int>(pane.left + pane.copy.width, desc.Width), (UINT)std::min<int>(pane.top + pane.copy.height, desc.Height), 1};
  if (box.right <= box.left || box.bottom <= box.top) return;
  c->CopySubresourceRegion(pane.copy.texture.Get(), 0, 0, 0, 0, source.Get(), 0, &box);
  DrawPassInto(pane.little, g.shrink.Get(), nullptr, pane.copy.view.Get());
  struct { ImVec4 tint; ImVec2 direction; float sigma, saturation; } look{{0, 0, 0, 0}, {1.0f / pane.little.width, 0}, std::max(0.5f, pane.radius / 4), 1};
  DrawPassInto(pane.blurred, g.blur.Get(), g.glass.Set(look), pane.little.view.Get());
  look.direction = {0, 1.0f / pane.little.height};
  look.saturation = pane.saturation;
  look.tint = pane.tint;
  DrawPassInto(pane.little, g.blur.Get(), g.glass.Set(look), pane.blurred.view.Get());
  c->OMSetRenderTargets(1, window.GetAddressOf(), nullptr);
}

} // namespace

void Init(ID3D11Device* device, ID3D11DeviceContext* context) {
  g.device = device;
  g.context = context;
  g.compute = device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
  device->CreateVertexShader(k_screen_vertex, sizeof k_screen_vertex, nullptr, &g.screen);
  device->CreatePixelShader(k_glass_shrink, sizeof k_glass_shrink, nullptr, &g.shrink);
  device->CreatePixelShader(k_glass_blur, sizeof k_glass_blur, nullptr, &g.blur);
  device->CreatePixelShader(k_tone, sizeof k_tone, nullptr, &g.tone);
  D3D11_SAMPLER_DESC sampler{};
  sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
  sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
  sampler.MaxLOD = D3D11_FLOAT32_MAX;
  device->CreateSamplerState(&sampler, &g.linear);
  D3D11_RASTERIZER_DESC raster{};
  raster.FillMode = D3D11_FILL_SOLID;
  raster.CullMode = D3D11_CULL_NONE;
  raster.DepthClipEnable = TRUE;
  device->CreateRasterizerState(&raster, &g.raster);
  raster.ScissorEnable = TRUE;
  device->CreateRasterizerState(&raster, &g.clipped);
  D3D11_BLEND_DESC blend{};
  blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  device->CreateBlendState(&blend, &g.opaque);
}

void Shutdown() { g = {}; }
ID3D11Device* Device() { return g.device.Get(); }
ID3D11DeviceContext* Context() { return g.context.Get(); }
bool HasCompute() { return g.compute; }

Texture MakeTexture(int width, int height, DXGI_FORMAT format, unsigned use, const void* pixels, int stride) {
  Texture out;
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = (UINT)std::max(1, width);
  desc.Height = (UINT)std::max(1, height);
  desc.MipLevels = desc.ArraySize = 1;
  desc.Format = format;
  desc.SampleDesc.Count = 1;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (use & Draw ? D3D11_BIND_RENDER_TARGET : 0) | (use & Write ? D3D11_BIND_UNORDERED_ACCESS : 0);
  std::vector<uint8_t> zeros;
  D3D11_SUBRESOURCE_DATA data{pixels, (UINT)stride, 0};
  if (!pixels) { // Direct3D doesn't promise what a new texture holds
    data.SysMemPitch = desc.Width * 16;
    zeros.resize((size_t)data.SysMemPitch * desc.Height);
    data.pSysMem = zeros.data();
  }
  if (!g.device || FAILED(g.device->CreateTexture2D(&desc, &data, &out.texture))) return {};
  g.device->CreateShaderResourceView(out.texture.Get(), nullptr, &out.view);
  if (use & Draw) g.device->CreateRenderTargetView(out.texture.Get(), nullptr, &out.target);
  if (use & Write) g.device->CreateUnorderedAccessView(out.texture.Get(), nullptr, &out.write);
  out.width = (int)desc.Width;
  out.height = (int)desc.Height;
  return out;
}

ID3D11Buffer* Constants::SetBytes(const void* data, size_t size) {
  if (!buffer_) {
    const D3D11_BUFFER_DESC desc{(UINT)size, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    if (!g.device || FAILED(g.device->CreateBuffer(&desc, nullptr, &buffer_))) return nullptr;
  }
  D3D11_MAPPED_SUBRESOURCE mapped;
  if (FAILED(g.context->Map(buffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return nullptr;
  memcpy(mapped.pData, data, size);
  g.context->Unmap(buffer_.Get(), 0);
  return buffer_.Get();
}

void DrawPass(ID3D11PixelShader* shader, ID3D11Buffer* constants, ID3D11ShaderResourceView* source) {
  SetPass(shader, constants, source);
  g.context->RSSetState(g.clipped.Get());
  g.context->Draw(3, 0);
}

void DrawPassInto(const Texture& target, ID3D11PixelShader* shader, ID3D11Buffer* constants, ID3D11ShaderResourceView* source) {
  ID3D11ShaderResourceView* none = nullptr;
  g.context->PSSetShaderResources(0, 1, &none); // it may be what is drawn into next
  g.context->OMSetRenderTargets(1, target.target.GetAddressOf(), nullptr);
  const D3D11_VIEWPORT view{0, 0, (float)target.width, (float)target.height, 0, 1};
  g.context->RSSetViewports(1, &view);
  SetPass(shader, constants, source);
  g.context->RSSetState(g.raster.Get());
  g.context->Draw(3, 0);
  g.context->PSSetShaderResources(0, 1, &none);
}

void Glass(ImDrawList* dl, int id, ImVec2 min, ImVec2 max, float rounding, float radius, float saturation, ImU32 tint) {
  if (!g.device || max.x - min.x < 1 || max.y - min.y < 1) return;
  Pane& pane = g.panes[id];
  // What lies just outside the pane shows in its blur too, as far as the window goes.
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  const float margin = radius * 2;
  pane.left = (int)std::max(0.0f, std::floor(min.x - margin));
  pane.top = (int)std::max(0.0f, std::floor(min.y - margin));
  const int width = (int)std::min(window.x, std::ceil(max.x + margin)) - pane.left, height = (int)std::min(window.y, std::ceil(max.y + margin)) - pane.top;
  if (width < 4 || height < 4) return;
  if (pane.copy.width != width || pane.copy.height != height) {
    pane.copy = MakeTexture(width, height, DXGI_FORMAT_R8G8B8A8_UNORM);
    pane.little = MakeTexture(width / 4, height / 4, DXGI_FORMAT_R8G8B8A8_UNORM, Draw);
    pane.blurred = MakeTexture(width / 4, height / 4, DXGI_FORMAT_R8G8B8A8_UNORM, Draw);
  }
  if (!pane.copy || !pane.little || !pane.blurred) return;
  pane.radius = radius;
  pane.saturation = saturation;
  pane.tint = ImGui::ColorConvertU32ToFloat4(tint);
  dl->AddCallback([](const ImDrawList*, const ImDrawCmd* cmd) {
    if (const auto pane = g.panes.find(*(const int*)cmd->UserCallbackData); pane != g.panes.end()) Render(pane->second);
  }, &id, sizeof id);
  dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState);
  const ImVec2 origin((float)pane.left, (float)pane.top), size((float)width, (float)height);
  dl->AddImageRounded(pane.little.Id(), min, max, (min - origin) / size, (max - origin) / size, IM_COL32_WHITE, rounding);
}

void BeginTone(ImDrawList* dl, float saturation) {
  dl->AddCallback([](const ImDrawList*, const ImDrawCmd* cmd) {
    const struct { float saturation, pad[3]; } look{*(const float*)cmd->UserCallbackData, {}};
    ID3D11Buffer* constants = g.toned.Set(look);
    g.context->PSSetConstantBuffers(0, 1, &constants);
    g.context->PSSetShader(g.tone.Get(), nullptr, 0);
  }, &saturation, sizeof saturation);
}
void EndTone(ImDrawList* dl) { dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState); }

} // namespace som::gpu
