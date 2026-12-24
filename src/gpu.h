#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include "imgui.h"

// The graphics card, shared by everything that draws more than ImGui's shapes: text, smoke, the genre
// cards and glass.
namespace som::gpu {

using Microsoft::WRL::ComPtr;

void Init(ID3D11Device* device, ID3D11DeviceContext* context);
void Shutdown();
ID3D11Device* Device();
ID3D11DeviceContext* Context();
bool HasCompute(); // Direct3D 11 hardware; the smoke needs it

struct Texture {
  ComPtr<ID3D11Texture2D> texture;
  ComPtr<ID3D11ShaderResourceView> view;     // to read
  ComPtr<ID3D11RenderTargetView> target;     // to draw into, when made for it
  ComPtr<ID3D11UnorderedAccessView> write;   // to compute into, when made for it
  int width = 0, height = 0;
  explicit operator bool() const { return view != nullptr; }
  ImTextureID Id() const { return (ImTextureID)(intptr_t)view.Get(); }
};
enum Use : unsigned { Read = 0, Draw = 1, Write = 2 };
// `pixels`, when given, fills it, `stride` bytes a row. Otherwise it starts as zeros.
Texture MakeTexture(int width, int height, DXGI_FORMAT format, unsigned use = Read, const void* pixels = nullptr, int stride = 0);

// A constant buffer, set whole.
class Constants {
public:
  template <class T> ID3D11Buffer* Set(const T& value) { static_assert(sizeof(T) % 16 == 0); return SetBytes(&value, sizeof value); }

private:
  ID3D11Buffer* SetBytes(const void* data, size_t size);
  ComPtr<ID3D11Buffer> buffer_;
};

// A triangle over the whole of the viewport, coloured by `shader`.
void DrawPass(ID3D11PixelShader* shader, ID3D11Buffer* constants, ID3D11ShaderResourceView* source);
// The same, with the viewport set to a whole texture.
void DrawPassInto(const Texture& target, ID3D11PixelShader* shader, ID3D11Buffer* constants, ID3D11ShaderResourceView* source);

// Blurred, tinted glass over whatever `dl` has drawn so far, in a rounded box. `radius` is how far it blurs.
// `id` tells one pane from another between frames.
void Glass(ImDrawList* dl, int id, ImVec2 min, ImVec2 max, float rounding, float radius, float saturation, ImU32 tint);

// What `dl` draws between these two loses its colour: 0 is grey, 1 leaves it alone.
void BeginTone(ImDrawList* dl, float saturation);
void EndTone(ImDrawList* dl);

} // namespace som::gpu
