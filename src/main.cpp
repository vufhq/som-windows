// som for Windows: a Dear ImGui (DirectX 11) music app on real catalog data, playing through the
// official YouTube player.
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <shlobj.h>
#include <algorithm>
#include <chrono>
#include <string>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include "app.h"
#include "artwork.h"
#include "async.h"
#include "files.h"
#include "net.h"
#include "theme.h"
#include "util.h"
#include "webview.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
IDXGISwapChain* g_swapChain = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
UINT g_resizeWidth = 0, g_resizeHeight = 0;
bool g_occluded = false;
bool g_frameDue = false; // a network result arrived; draw it without waiting out the idle delay

som::PlayerHost g_host;
som::Fonts g_fonts;
float g_dpi = 1.0f;
bool g_fontsDirty = true;
std::wstring g_exeDir;
std::chrono::steady_clock::time_point g_lastInput = std::chrono::steady_clock::now();

constexpr int kMinWidth = 1000, kMinHeight = 660;
constexpr wchar_t kClassName[] = L"som.desktop";
constexpr UINT kNetWake = WM_APP + 1;

void CreateRenderTarget() {
  ID3D11Texture2D* back = nullptr;
  g_swapChain->GetBuffer(0, IID_PPV_ARGS(&back));
  if (back) { g_device->CreateRenderTargetView(back, nullptr, &g_rtv); back->Release(); }
}

void CleanupRenderTarget() {
  if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
}

bool CreateDeviceD3D(HWND hwnd) {
  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 2;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = hwnd;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;

  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
  D3D_FEATURE_LEVEL level;
  HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                             D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &level, &g_context);
  if (hr == DXGI_ERROR_UNSUPPORTED)
    hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2,
                                       D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &level, &g_context);
  if (FAILED(hr)) return false;
  CreateRenderTarget();
  return true;
}

void CleanupDeviceD3D() {
  CleanupRenderTarget();
  if (g_swapChain) { g_swapChain->Release(); g_swapChain = nullptr; }
  if (g_context) { g_context->Release(); g_context = nullptr; }
  if (g_device) { g_device->Release(); g_device = nullptr; }
}

ImFont* AddFont(const wchar_t* file, float px, int oversample = 3) {
  // Latin plus Latin Extended, general punctuation, the trade mark sign and arrows: enough for
  // most artist names.
  static const ImWchar ranges[] = {0x0020, 0x024F, 0x1E00, 0x1EFF, 0x2010, 0x2044, 0x2122, 0x2122, 0x2190, 0x2199, 0};
  ImGuiIO& io = ImGui::GetIO();
  const std::wstring path = g_exeDir + L"\\fonts\\" + file;
  if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
    ImFontConfig cfg;
    cfg.SizePixels = px * g_dpi;
    return io.Fonts->AddFontDefault(&cfg);
  }
  ImFontConfig cfg;
  cfg.OversampleH = oversample;
  cfg.OversampleV = oversample > 1 ? 2 : 1;
  return io.Fonts->AddFontFromFileTTF(som::Narrow(path).c_str(), px * g_dpi, &cfg, ranges);
}

ImFont* AddStyle(const som::tokens::type::Style& style) {
  // Large glyphs need no oversampling, which keeps the atlas small at high DPI.
  return AddFont(som::Widen(style.file).c_str(), style.size, style.size >= 30 ? 1 : 3);
}

void BuildFonts() {
  namespace type = som::tokens::type;
  ImGuiIO& io = ImGui::GetIO();
  io.Fonts->Clear();
  g_fonts.body = AddStyle(type::kBody); // first: ImGui's own widgets use it
  g_fonts.wordmark = AddStyle(type::kWordmark);
  g_fonts.hero = AddStyle(type::kHero);
  g_fonts.display = AddStyle(type::kDisplay);
  g_fonts.title = AddStyle(type::kTitle);
  g_fonts.headline = AddStyle(type::kHeadline);
  g_fonts.bodyStrong = AddStyle(type::kBodyStrong);
  g_fonts.label = AddStyle(type::kLabel);
  g_fonts.meta = AddStyle(type::kMeta);
  g_fonts.caption = AddStyle(type::kCaption);
  g_fonts.micro = AddStyle(type::kMicro);
  io.FontDefault = g_fonts.body;
  ImGui_ImplDX11_InvalidateDeviceObjects();
  ImGui_ImplDX11_CreateDeviceObjects();
  som::AppApplyStyle(g_dpi);
  g_fontsDirty = false;
}

COLORREF ToColorRef(ImU32 col) {
  return RGB((col >> IM_COL32_R_SHIFT) & 0xFF, (col >> IM_COL32_G_SHIFT) & 0xFF, (col >> IM_COL32_B_SHIFT) & 0xFF);
}

void ApplyWindowTheme(HWND hwnd) {
  BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
  COLORREF caption = ToColorRef(theme::kBg), border = RGB(28, 28, 28);
  DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof caption);
  DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof border);
  // A one-pixel frame keeps the system shadow and snap animations on a borderless window.
  MARGINS margins{0, 0, 1, 0};
  DwmExtendFrameIntoClientArea(hwnd, &margins);
}

LRESULT HitTest(HWND hwnd, LPARAM lParam) {
  POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
  ScreenToClient(hwnd, &pt);
  RECT rc;
  GetClientRect(hwnd, &rc);
  if (!IsZoomed(hwnd) && !som::AppFullscreen()) {
    const int b = (int)(6 * g_dpi);
    const bool left = pt.x < b, right = pt.x >= rc.right - b, top = pt.y < b, bottom = pt.y >= rc.bottom - b;
    if (top && left) return HTTOPLEFT;
    if (top && right) return HTTOPRIGHT;
    if (bottom && left) return HTBOTTOMLEFT;
    if (bottom && right) return HTBOTTOMRIGHT;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    if (top) return HTTOP;
    if (bottom) return HTBOTTOM;
  }
  const som::Chrome& chrome = som::AppChrome();
  if (!PtInRect(&chrome.caption, pt) || PtInRect(&chrome.controls, pt)) return HTCLIENT;
  for (const RECT& hole : chrome.holes)
    if (PtInRect(&hole, pt)) return HTCLIENT;
  return HTCAPTION;
}

LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return 1;

  switch (msg) {
    case WM_NCCALCSIZE:
      if (wParam == TRUE) {
        // Remove the standard frame. A maximized window would otherwise overhang the monitor by
        // the resize border, so pull it back in.
        if (IsZoomed(hwnd) && !som::AppFullscreen()) {
          auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
          const UINT dpi = GetDpiForWindow(hwnd);
          const int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
          const int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
          p->rgrc[0].left += fx;
          p->rgrc[0].right -= fx;
          p->rgrc[0].top += fy;
          p->rgrc[0].bottom -= fy;
        }
        return 0;
      }
      break;
    case WM_NCHITTEST:
      return HitTest(hwnd, lParam);
    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
      info->ptMinTrackSize = {(LONG)(kMinWidth * g_dpi), (LONG)(kMinHeight * g_dpi)};
      return 0;
    }
    case WM_SIZE:
      if (wParam != SIZE_MINIMIZED) { g_resizeWidth = LOWORD(lParam); g_resizeHeight = HIWORD(lParam); }
      return 0;
    case WM_DPICHANGED: {
      g_dpi = HIWORD(wParam) / 96.0f;
      g_fontsDirty = true;
      const RECT* r = reinterpret_cast<RECT*>(lParam);
      SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }
    case kNetWake:
      g_frameDue = true;
      return 0;
    case WM_MOUSEMOVE: case WM_MOUSEWHEEL: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN:
    case WM_RBUTTONUP: case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR:
    case WM_SYSKEYDOWN: case WM_MOUSELEAVE: case WM_SETFOCUS: case WM_KILLFOCUS:
      g_lastInput = std::chrono::steady_clock::now();
      break;
    case WM_APPCOMMAND: {
      const int cmd = GET_APPCOMMAND_LPARAM(lParam);
      if (cmd == APPCOMMAND_MEDIA_PLAY_PAUSE || cmd == APPCOMMAND_MEDIA_PLAY || cmd == APPCOMMAND_MEDIA_PAUSE ||
          cmd == APPCOMMAND_MEDIA_NEXTTRACK || cmd == APPCOMMAND_MEDIA_PREVIOUSTRACK || cmd == APPCOMMAND_MEDIA_STOP) {
        som::AppOnMediaKey(cmd);
        return TRUE;
      }
      break;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_SYSCOMMAND:
      if ((wParam & 0xfff0) == SC_KEYMENU) return 0; // no Alt menu beep
      break;
    case WM_CLOSE:
      som::AppShutdown();
      g_host.Close();
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// `ms`, or less when a timer is due before then.
DWORD SleepMs(long long ms) {
  const double timer = som::async::SecondsUntilNextTimer();
  if (timer >= 0) ms = std::min(ms, (long long)(timer * 1000) + 1);
  return (DWORD)std::clamp(ms, 0ll, (long long)INFINITE);
}

std::wstring WebViewDataDir() {
  const std::wstring local = som::files::Local();
  return local.empty() ? local : local + L"\\WebView2";
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCmd) {
  // One som at a time: a second launch brings the running window forward. One trying out another
  // profile (SOM_PROFILE_DIR) runs beside it.
  const bool ownProfile = GetEnvironmentVariableW(L"SOM_PROFILE_DIR", nullptr, 0) > 0;
  HANDLE mutex = CreateMutexW(nullptr, TRUE, ownProfile ? nullptr : L"Local\\som.desktop.instance");
  if (!ownProfile && GetLastError() == ERROR_ALREADY_EXISTS) {
    if (HWND existing = FindWindowW(kClassName, nullptr)) {
      if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
      SetForegroundWindow(existing);
    }
    return 0;
  }

  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  g_exeDir = som::ExeDir();

  WNDCLASSEXW wc{sizeof wc};
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
  wc.hIconSm = wc.hIcon;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = CreateSolidBrush(ToColorRef(theme::kBg)); // no white flash before the first frame
  wc.lpszClassName = kClassName;
  RegisterClassExW(&wc);

  // Open at 1320x860 (scaled), centred on the monitor under the cursor.
  POINT cursor;
  GetCursorPos(&cursor);
  HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{sizeof mi};
  GetMonitorInfoW(monitor, &mi);
  UINT dpiX = 96, dpiY = 96;
  if (HMODULE shcore = LoadLibraryW(L"shcore.dll")) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (auto fn = reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(shcore, "GetDpiForMonitor"))) fn(monitor, 0, &dpiX, &dpiY);
    FreeLibrary(shcore);
  }
  g_dpi = dpiX / 96.0f;
  const RECT work = mi.rcWork;
  const int w = std::min((int)(1320 * g_dpi), (int)(work.right - work.left));
  const int h = std::min((int)(860 * g_dpi), (int)(work.bottom - work.top));
  HWND hwnd = CreateWindowExW(0, kClassName, L"som", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                              work.left + (work.right - work.left - w) / 2, work.top + (work.bottom - work.top - h) / 2,
                              w, h, nullptr, nullptr, instance, nullptr);
  g_dpi = GetDpiForWindow(hwnd) / 96.0f;
  ApplyWindowTheme(hwnd);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);

  if (!CreateDeviceD3D(hwnd)) {
    CleanupDeviceD3D();
    MessageBoxW(hwnd, L"som needs DirectX 11 graphics to run.", L"som", MB_ICONERROR);
    return 1;
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr; // layout is fixed; nothing to persist
  ImGui_ImplWin32_Init(hwnd);
  ImGui_ImplDX11_Init(g_device, g_context);

  som::async::SetWaker([hwnd] { PostMessageW(hwnd, kNetWake, 0, 0); });
  som::net::Init();
  som::AppInit(hwnd, &g_host, g_device);
  BuildFonts();
  g_host.Create(hwnd, g_exeDir + L"\\web", WebViewDataDir(), [](const std::string& json) { som::AppOnPlayerMessage(json); });

  ShowWindow(hwnd, showCmd == SW_SHOWMINIMIZED ? SW_SHOWMINIMIZED : SW_SHOWNORMAL);
  UpdateWindow(hwnd);

  using Clock = std::chrono::steady_clock;
  bool done = false;
  auto lastFrame = Clock::now();
  while (!done) {
    // A lighter footprint. Messages are always pumped (the player page and the network talk to us
    // through them) but a frame is drawn only when it is due: right away after input or a network
    // result, otherwise when the UI's wait has passed (0 while animating, ~33 ms while music plays,
    // 250 ms when nothing moves). Minimized, nothing is drawn at all.
    for (;;) {
      MSG msg;
      while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.message == WM_QUIT) done = true;
      }
      if (done) break;
      if (IsIconic(hwnd)) { som::async::RunReady(); MsgWaitForMultipleObjects(0, nullptr, FALSE, SleepMs(INFINITE), QS_ALLINPUT); continue; }
      if (som::async::RunReady()) g_frameDue = true;
      const auto now = Clock::now();
      const long long waitMs = g_occluded ? 250
                             : g_frameDue || now - g_lastInput < std::chrono::milliseconds(250) ? 0
                             : som::AppIdleWaitMs();
      const long long elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFrame).count();
      if (elapsed >= waitMs) break;
      MsgWaitForMultipleObjects(0, nullptr, FALSE, SleepMs(waitMs - elapsed), QS_ALLINPUT);
    }
    if (done) break;
    lastFrame = Clock::now();
    g_frameDue = false;

    if (g_occluded && g_swapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) continue;
    g_occluded = false;

    if (g_resizeWidth && g_resizeHeight) {
      CleanupRenderTarget();
      g_swapChain->ResizeBuffers(0, g_resizeWidth, g_resizeHeight, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
      g_resizeWidth = g_resizeHeight = 0;
      CreateRenderTarget();
    }
    if (g_fontsDirty) BuildFonts();

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    som::AppFrame(g_fonts, g_dpi);
    ImGui::Render();

    const ImVec4 bg = ImGui::ColorConvertU32ToFloat4(theme::kBg);
    const float clear[4] = {bg.x, bg.y, bg.z, 1.0f};
    g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
    g_context->ClearRenderTargetView(g_rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_occluded = g_swapChain->Present(1, 0) == DXGI_STATUS_OCCLUDED;

  }

  som::async::SetWaker({});
  som::net::Shutdown();
  som::artwork::Shutdown();
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  CleanupDeviceD3D();
  CoUninitialize();
  if (mutex) CloseHandle(mutex);
  return 0;
}
