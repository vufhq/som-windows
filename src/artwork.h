#pragma once
#include <string>
#include "imgui.h"

struct ID3D11Device;

// Album artwork: downloaded in the background, decoded with WIC, kept as GPU textures (LRU).
namespace som::artwork {

void Init(ID3D11Device* device);
void BeginFrame();
void Shutdown();

// The texture for an iTunes artwork URL (artworkUrl100) drawn `px` physical pixels wide, or 0 while
// it loads. A smaller size already on hand stands in until the right one arrives. `fade` receives a
// 0..1 fade-in amount.
ImTextureID Get(const std::string& artworkUrl100, float px, float* fade = nullptr);
// True while any artwork is fading in.
bool Animating();

// The same artwork at another size: iTunes URLs end in ".../100x100bb.jpg".
std::string Url(const std::string& artworkUrl100, int size);
// The size to ask for when drawing `px` pixels wide, capped at what iTunes serves.
int PixelSize(float px);

} // namespace som::artwork
