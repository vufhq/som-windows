#pragma once
#include <windows.h>
#include <string>

struct ImFont;
struct ID3D11Device;

namespace som {

// One font per text style in the design tokens (som_tokens.h, `type`), baked at its size.
struct Fonts {
  ImFont* wordmark = nullptr;   // wordmark    Inter SemiBold 32
  ImFont* hero = nullptr;       // hero        Inter SemiBold 40; also the full player's lyrics (24-40)
  ImFont* display = nullptr;    // display     Inter SemiBold 26
  ImFont* title = nullptr;      // title       Inter SemiBold 20
  ImFont* headline = nullptr;   // headline    Inter SemiBold 15
  ImFont* bodyStrong = nullptr; // body-strong Inter Medium 15
  ImFont* body = nullptr;       // body        Inter Regular 14
  ImFont* label = nullptr;      // label       Inter Medium 14
  ImFont* meta = nullptr;       // meta        Inter Regular 13
  ImFont* caption = nullptr;    // caption     Inter Medium 12
  ImFont* micro = nullptr;      // micro       Inter Regular 11
};

// Client-space rectangles the window procedure needs for hit testing the custom title bar.
struct Chrome {
  RECT caption{};  // draggable band along the top
  RECT controls{}; // minimize / maximize / close, excluded from dragging
  RECT holes[4]{}; // controls inside the band (the search field, the avatar), also excluded
};

void AppInit(HWND hwnd, ID3D11Device* device);
void AppApplyStyle(float dpi);
void AppFrame(const Fonts& fonts, float dpi);
void AppBecameActive(); // Windows has brought som to the front
void AppOnMediaKey(int appCommand);
void AppShutdown(); // the window is closing: saves what there is to save
void AppClose();    // everything behind the interface goes, once the window has

const Chrome& AppChrome();
// The window covers its monitor (the full player's full screen): no resize border or frame inset.
bool AppFullscreen();
// How long the render loop may sleep between frames once input has settled: 0 while something
// animates, a relaxed rate while only playback moves, and a long wait when nothing does.
int AppIdleWaitMs();

} // namespace som
