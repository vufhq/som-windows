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

// `web` fetches a cover that isn't from the music server; the tests pass their own.
using Web = std::function<Task<std::optional<std::string>>(std::string url)>;
void Init(ID3D11Device* device, Web web = {});
// Where covers from the music server come from: MusicServer::CoverArt, which adds the key and any
// access token.
using Covers = std::function<Task<std::optional<std::string>>(std::string id, int size)>;
void SetCovers(Covers covers);
// New server settings: covers from the old server are dropped.
void ForgetCovers();

// A cover as the picture file it is, from the music server or the web.
Task<std::optional<std::string>> Fetch(std::string artwork, int size);

void BeginFrame();
void Shutdown();

struct Cover {
  ImTextureID texture{}; // none while it loads
  float fade = 1;        // how far it has faded in, 0…1
  ImVec2 uv0{0, 0}, uv1{1, 1}; // the square in the middle of a picture that isn't one
  explicit operator bool() const { return texture != ImTextureID{}; }
};
// An iTunes artwork URL (artworkUrl100) or a server cover ("som-server-cover:…"), drawn `px` pixels wide. A
// size already on hand stands in until the right one arrives.
Cover Get(const std::string& artwork, float px);
// Backdrop::Shrink's copy of the cover, for the full player's backdrop; nothing until it has arrived.
const std::vector<uint8_t>* Little(const std::string& artwork);
// True while any artwork is fading in.
bool Animating();

// The same artwork at another size: iTunes URLs end in ".../100x100bb.jpg".
std::string Url(const std::string& artworkUrl100, int size);
// The size to ask for when drawing `px` pixels wide, capped at what iTunes serves.
int PixelSize(float px);

} // namespace som::artwork
