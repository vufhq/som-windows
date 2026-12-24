#pragma once
#include <functional>
#include <optional>
#include <string>
#include "async.h"
#include "imgui.h"

struct ID3D11Device;

// Album artwork: downloaded in the background, decoded with WIC, kept as GPU textures (LRU). Covers
// from the listener's music server are kept in memory only, by cover ID and size: never on disk, and
// never under an address that carries the key.
namespace som::artwork {

void Init(ID3D11Device* device);
// Where covers from the music server come from: MusicServer::CoverArt, which adds the key and any
// access token.
using Covers = std::function<Task<std::optional<std::string>>(std::string id, int size)>;
void SetCovers(Covers covers);
// New server settings: covers from the old server are dropped.
void ForgetCovers();

void BeginFrame();
void Shutdown();

// The texture for an iTunes artwork URL (artworkUrl100) or a server cover ("som-server-cover:…") drawn `px` physical pixels wide, or 0 while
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
