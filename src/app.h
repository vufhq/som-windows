#pragma once
#include <windows.h>
#include <string>

struct ImFont;
struct ID3D11Device;

namespace som {

class PlayerHost;

struct Fonts {
  ImFont* body = nullptr;     // Inter Regular 14
  ImFont* medium = nullptr;   // Inter Medium 14
  ImFont* detail = nullptr;   // Inter Regular 12 (not "small": rpcndr.h defines that as a macro)
  ImFont* caption = nullptr;  // Inter Medium 10.5, used for tracked uppercase labels
  ImFont* heading = nullptr;  // Inter SemiBold 20
  ImFont* title = nullptr;    // Inter SemiBold 30
  ImFont* wordmark = nullptr; // Inter Medium 17
};

// Client-space rectangles the window procedure needs for hit testing the custom title bar.
struct Chrome {
  RECT caption{};  // draggable title bar
  RECT controls{}; // minimize / maximize / close, excluded from dragging
};

void AppInit(HWND hwnd, PlayerHost* host, ID3D11Device* device);
void AppApplyStyle(float dpi);
void AppFrame(const Fonts& fonts, float dpi);
void AppOnPlayerMessage(const std::string& json);
void AppOnMediaKey(int appCommand);
void AppShutdown();

const Chrome& AppChrome();
// Where the official YouTube player must sit this frame, in client pixels. It is always on screen.
RECT AppPlayerRect();
// How long the render loop may sleep between frames once input has settled: 0 while something
// animates, a relaxed rate while only playback moves, and a long wait when nothing does.
int AppIdleWaitMs();

} // namespace som
