// som for Windows: the window itself, its Direct3D device, and when to draw. What is in it is in ui/.
#include <windows.h>
#include <windowsx.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include "artwork.h"
#include "async.h"
#include "gpu.h"
#include "net.h"
#include "now_playing.h"
#include "type.h"
#include "ui/window.h"
#include "update.h"
#include "util.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

using som::gpu::ComPtr;
using Clock = std::chrono::steady_clock;
namespace ui = som::ui;

// The Mac's sizes, in points: a pixel each at 96 DPI.
constexpr int kWidth = 1180, kHeight = 780, kMinWidth = 880, kMinHeight = 580;
constexpr wchar_t kClassName[] = L"som.desktop";
constexpr UINT kWake = WM_APP + 1;

ComPtr<ID3D11Device> g_device;
ComPtr<ID3D11DeviceContext> g_context;
ComPtr<IDXGISwapChain> g_swapChain;
ComPtr<ID3D11RenderTargetView> g_target;
SIZE g_resize{};

std::unique_ptr<som::AppModel> g_app;
std::unique_ptr<ui::Window> g_window;
std::unique_ptr<som::SystemControls> g_controls; // Windows' media controls
std::unique_ptr<som::NowPlaying> g_nowPlaying;
float g_dpi = 1;
bool g_frameDue = true;   // something happened: draw it now
bool g_fullScreen = false; // over the whole monitor, without an edge
WINDOWPLACEMENT g_placement{sizeof g_placement}; // where it was before that
Clock::time_point g_lastInput = Clock::now();

// The monitor's, or SOM_DPI's: for seeing it at another scaling without changing the display settings.
UINT DpiOf(HWND hwnd) {
  static const UINT chosen = [] {
    wchar_t text[8]{};
    return GetEnvironmentVariableW(L"SOM_DPI", text, 8) > 0 ? (UINT)std::clamp(_wtoi(text), 0, 480) : 0;
  }();
  return chosen >= 96 ? chosen : GetDpiForWindow(hwnd);
}

// --- Direct3D ---

void MakeTarget() {
  ComPtr<ID3D11Texture2D> back;
  g_swapChain->GetBuffer(0, IID_PPV_ARGS(&back));
  if (back) g_device->CreateRenderTargetView(back.Get(), nullptr, &g_target);
}

bool MakeDevice(HWND hwnd) {
  DXGI_SWAP_CHAIN_DESC desc{};
  desc.BufferCount = 2;
  desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.OutputWindow = hwnd;
  desc.SampleDesc.Count = 1;
  desc.Windowed = TRUE;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
  // The software renderer when there is no graphics card to speak of, as in some virtual machines.
  for (const D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
    if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, (UINT)std::size(levels), D3D11_SDK_VERSION, &desc, &g_swapChain,
                                                &g_device, nullptr, &g_context))) {
      MakeTarget();
      return g_target != nullptr;
    }
  return false;
}

// --- The window ---

COLORREF ToColorRef(ImU32 color) { return RGB(color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF); }

void ApplyWindowTheme(HWND hwnd) {
  const BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
  const COLORREF caption = ToColorRef(som::look::kBg), border = RGB(38, 38, 44);
  DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof caption);
  DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof border);
  // A one-pixel frame keeps the system shadow and snap animations on a borderless window.
  const MARGINS margins{0, 0, 1, 0};
  DwmExtendFrameIntoClientArea(hwnd, &margins);
}

void ToggleFullScreen(HWND hwnd) {
  g_frameDue = true;
  if (g_fullScreen) {
    g_fullScreen = false;
    SetWindowLongPtrW(hwnd, GWL_STYLE, (GetWindowLongPtrW(hwnd, GWL_STYLE) & ~(LONG_PTR)WS_POPUP) | WS_OVERLAPPEDWINDOW);
    SetWindowPlacement(hwnd, &g_placement);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    return;
  }
  MONITORINFO monitor{sizeof monitor};
  if (!GetWindowPlacement(hwnd, &g_placement) || !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return;
  g_fullScreen = true; // first: WM_NCCALCSIZE must leave out a maximized window's inset
  // As a popup it goes over the taskbar too.
  SetWindowLongPtrW(hwnd, GWL_STYLE, (GetWindowLongPtrW(hwnd, GWL_STYLE) & ~(LONG_PTR)WS_OVERLAPPEDWINDOW) | WS_POPUP);
  const RECT& r = monitor.rcMonitor;
  SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
}

LRESULT HitTest(HWND hwnd, LPARAM lParam) {
  POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
  ScreenToClient(hwnd, &at);
  if (g_fullScreen) return HTCLIENT;
  RECT client;
  GetClientRect(hwnd, &client);
  if (!IsZoomed(hwnd)) {
    const int edge = (int)(6 * g_dpi);
    const bool left = at.x < edge, right = at.x >= client.right - edge, top = at.y < edge, bottom = at.y >= client.bottom - edge;
    if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
    if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
  }
  if (!g_window) return HTCLIENT;
  const ui::Window::Grip& grip = g_window->GetGrip();
  const ImVec2 point((float)at.x, (float)at.y);
  if (!grip.band.Contains(point) || std::any_of(grip.holes.begin(), grip.holes.end(), [&](const ui::Box& hole) { return hole.Contains(point); })) return HTCLIENT;
  return HTCAPTION;
}

void ReadMotionSetting() {
  BOOL animations = TRUE; // "Animation effects"
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
  ui::SetStill(!animations);
  g_frameDue = true;
}

// Where the window is, or goes back to from being maximized, minimized or full screen.
std::optional<som::Settings::Place> PlaceOf(HWND hwnd) {
  WINDOWPLACEMENT placement{sizeof placement};
  if (g_fullScreen) placement = g_placement;
  else if (!GetWindowPlacement(hwnd, &placement)) return std::nullopt;
  RECT r = placement.rcNormalPosition;
  // It is measured from the corner of what the taskbar leaves free.
  MONITORINFO monitor{sizeof monitor};
  if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &monitor)) OffsetRect(&r, monitor.rcWork.left - monitor.rcMonitor.left, monitor.rcWork.top - monitor.rcMonitor.top);
  const bool maximized = placement.showCmd == SW_SHOWMAXIMIZED || (placement.showCmd == SW_SHOWMINIMIZED && (placement.flags & WPF_RESTORETOMAXIMIZED));
  return som::Settings::Place{r.left, r.top, (int)std::lround((r.right - r.left) / g_dpi), (int)std::lround((r.bottom - r.top) / g_dpi), maximized};
}

// Saves what isn't saved as it changes.
void Closing(HWND hwnd) {
  if (!g_window) return;
  if (const auto place = PlaceOf(hwnd)) g_app->settings.window = place;
  g_window->Closing();
}

// The keyboard's media keys, when they come to the window. Windows' media controls get them otherwise.
void OnMediaKey(int command) {
  som::Player& player = g_app->player;
  switch (command) {
    case APPCOMMAND_MEDIA_PLAY_PAUSE: return player.Toggle();
    case APPCOMMAND_MEDIA_PLAY: if (!player.ShowPlaying()) player.Toggle(); return;
    case APPCOMMAND_MEDIA_PAUSE: case APPCOMMAND_MEDIA_STOP: return player.Pause();
    case APPCOMMAND_MEDIA_NEXTTRACK: return player.Next();
    case APPCOMMAND_MEDIA_PREVIOUSTRACK: return player.Previous();
  }
}
bool IsMediaKey(int command) {
  return command == APPCOMMAND_MEDIA_PLAY_PAUSE || command == APPCOMMAND_MEDIA_PLAY || command == APPCOMMAND_MEDIA_PAUSE || command == APPCOMMAND_MEDIA_STOP ||
         command == APPCOMMAND_MEDIA_NEXTTRACK || command == APPCOMMAND_MEDIA_PREVIOUSTRACK;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return 1;
  switch (msg) {
    case WM_NCCALCSIZE:
      if (wParam != TRUE) break;
      // No standard frame. A maximized window would overhang the monitor by its resize border, so that comes off.
      if (IsZoomed(hwnd) && !g_fullScreen) {
        RECT& client = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam)->rgrc[0];
        const UINT dpi = GetDpiForWindow(hwnd);
        const int pad = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        InflateRect(&client, -(GetSystemMetricsForDpi(SM_CXFRAME, dpi) + pad), -(GetSystemMetricsForDpi(SM_CYFRAME, dpi) + pad));
      }
      return 0;
    case WM_NCHITTEST:
      return HitTest(hwnd, lParam);
    case WM_GETMINMAXINFO:
      reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {(LONG)(kMinWidth * g_dpi), (LONG)(kMinHeight * g_dpi)};
      return 0;
    case WM_SIZE:
      if (wParam != SIZE_MINIMIZED) g_resize = {LOWORD(lParam), HIWORD(lParam)};
      g_frameDue = true;
      return 0;
    case WM_DPICHANGED: {
      g_dpi = DpiOf(hwnd) / 96.0f;
      ui::SetScale(g_dpi);
      const RECT& r = *reinterpret_cast<RECT*>(lParam);
      SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }
    case kWake:
      g_frameDue = true;
      return 0;
    case WM_MOUSEMOVE: case WM_NCMOUSEMOVE: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP: case WM_CHAR: case WM_MOUSELEAVE: case WM_NCMOUSELEAVE:
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_PAINT:
      g_lastInput = Clock::now();
      g_frameDue = true;
      break;
    case WM_APPCOMMAND:
      // A song shown in Windows' media controls gets the key from there: passed on, it comes back once.
      if (!g_app || !IsMediaKey(GET_APPCOMMAND_LPARAM(lParam)) || (g_nowPlaying && g_nowPlaying->Showing())) break;
      OnMediaKey(GET_APPCOMMAND_LPARAM(lParam));
      g_frameDue = true;
      return TRUE;
    case WM_ACTIVATE:
      if (LOWORD(wParam) != WA_INACTIVE && g_app) g_app->BecameActive();
      break;
    case WM_SETTINGCHANGE:
      ReadMotionSetting();
      break;
    case WM_POWERBROADCAST:
      if (wParam == PBT_POWERSETTINGCHANGE) {
        const auto& setting = *reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
        if (setting.PowerSetting == GUID_POWER_SAVING_STATUS && g_window) g_window->ui.host.saver = *reinterpret_cast<const DWORD*>(setting.Data) != 0;
      }
      return TRUE;
    case WM_ERASEBKGND:
      return 1;
    case WM_SYSCOMMAND:
      if ((wParam & 0xfff0) == SC_KEYMENU) return 0; // no Alt menu beep
      break;
    case WM_CLOSE:
      Closing(hwnd);
      som::update::RunPendingInstaller();
      DestroyWindow(hwnd);
      return 0;
    case WM_ENDSESSION: // Windows is shutting down, and ends som after this
      if (wParam) Closing(hwnd);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// Other windows cover all of it. A flip-model swap chain isn't told, so it is worked out from what lies above.
bool IsCovered(HWND hwnd) {
  // For taking pictures of it while something else is in front.
  static const bool anyway = GetEnvironmentVariableW(L"SOM_DRAW_COVERED", nullptr, 0) > 0;
  if (anyway) return false;
  RECT mine;
  if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &mine, sizeof mine))) return false;
  HRGN left = CreateRectRgnIndirect(&mine);
  bool covered = false;
  for (HWND above = GetWindow(hwnd, GW_HWNDPREV); above && !covered; above = GetWindow(above, GW_HWNDPREV)) {
    if (!IsWindowVisible(above) || IsIconic(above) || (GetWindowLongW(above, GWL_EXSTYLE) & (WS_EX_LAYERED | WS_EX_TRANSPARENT))) continue;
    DWORD cloaked = 0;
    RECT bounds;
    if (SUCCEEDED(DwmGetWindowAttribute(above, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) continue;
    if (FAILED(DwmGetWindowAttribute(above, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof bounds))) continue;
    // Rounded corners let what is behind them show, so only a window that goes past the edges covers them.
    HRGN other = CreateRectRgnIndirect(&bounds);
    covered = CombineRgn(left, left, other, RGN_DIFF) == NULLREGION;
    DeleteObject(other);
  }
  DeleteObject(left);
  return covered;
}

// Waits for a message, or until something is due.
void Rest(double seconds) {
  const double timer = som::async::SecondsUntilNextTimer();
  if (timer >= 0) seconds = seconds < 0 ? timer : std::min(seconds, timer);
  const DWORD ms = seconds < 0 ? INFINITE : (DWORD)std::clamp(seconds * 1000 + 0.5, 0.0, 3'600'000.0);
  MsgWaitForMultipleObjectsEx(0, nullptr, ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

void DrawFrame(HWND hwnd) {
  if (g_resize.cx && g_resize.cy) {
    g_target.Reset();
    g_swapChain->ResizeBuffers(0, (UINT)g_resize.cx, (UINT)g_resize.cy, DXGI_FORMAT_UNKNOWN, 0);
    g_resize = {};
    MakeTarget();
  }
  if (!g_target) return;
  ui::Host& host = g_window->ui.host;
  host.maximized = IsZoomed(hwnd) != FALSE;
  host.fullScreen = g_fullScreen;
  som::type::BeginFrame();
  som::artwork::BeginFrame();
  ImGui_ImplDX11_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::NewFrame();
  g_window->Frame();
  ImGui::Render();
  const ImVec4 page = ImGui::ColorConvertU32ToFloat4(som::look::kBg);
  g_context->OMSetRenderTargets(1, g_target.GetAddressOf(), nullptr);
  g_context->ClearRenderTargetView(g_target.Get(), &page.x);
  ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

void Run(HWND hwnd) {
  // Messages are always seen to: the network and the player speak through them. A frame is drawn only when one
  // is due: after input, when an answer has arrived, and as often as what moves on the page asks for. Nothing
  // is drawn while the window is minimized or covered.
  constexpr double kSettle = 0.12;  // after input, for what follows from it
  constexpr double kLookAgain = 0.5; // how often to see whether it is still covered
  Clock::time_point lastFrame = Clock::now(), lastLook{};
  bool hidden = false;
  const auto since = [](Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); };
  for (;;) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) return;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (som::async::RunReady()) g_frameDue = true;
    som::update::Tick();
    if (g_nowPlaying) g_nowPlaying->Update(); // minimized or covered too
    if (IsIconic(hwnd)) { Rest(-1); continue; }

    const double next = ui::NextFrameIn(), waited = since(lastFrame);
    if (!g_frameDue && since(g_lastInput) >= kSettle && (next < 0 || waited < next)) {
      Rest(next < 0 ? -1 : next - waited);
      continue;
    }
    if (since(lastLook) >= kLookAgain || hidden) {
      lastLook = Clock::now();
      hidden = IsCovered(hwnd) || g_swapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED;
    }
    if (hidden) { Rest(kLookAgain); continue; }
    lastFrame = Clock::now();
    g_frameDue = false;
    DrawFrame(hwnd);
    g_swapChain->Present(1, 0);
  }
}

// Where it was last time. The first time, or when that screen is gone: in the middle of the one the pointer is on,
// at the Mac's default size.
HWND Open(HINSTANCE instance, const std::optional<som::Settings::Place>& last) {
  POINT cursor;
  GetCursorPos(&cursor);
  HMONITOR screen = nullptr;
  if (last) {
    const RECT before{last->x, last->y, last->x + last->width, last->y + last->height};
    screen = MonitorFromRect(&before, MONITOR_DEFAULTTONULL);
  }
  const bool again = screen != nullptr;
  MONITORINFO monitor{sizeof monitor};
  GetMonitorInfoW(again ? screen : MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &monitor);
  const RECT& work = monitor.rcWork;
  HWND hwnd = CreateWindowExW(0, kClassName, L"som", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, work.left, work.top, 100, 100, nullptr, nullptr, instance, nullptr);
  if (!hwnd) return nullptr;
  g_dpi = DpiOf(hwnd) / 96.0f;
  ApplyWindowTheme(hwnd);
  const auto pixels = [](int points) { return (int)std::lround(points * g_dpi); };
  const int width = std::min(pixels(again ? std::max(last->width, kMinWidth) : kWidth), (int)(work.right - work.left));
  const int height = std::min(pixels(again ? std::max(last->height, kMinHeight) : kHeight), (int)(work.bottom - work.top));
  int x = (work.left + work.right - width) / 2, y = (work.top + work.bottom - height) / 2;
  if (again) { // never with its title bar out of reach
    x = std::clamp(last->x, (int)work.left - width + pixels(200), (int)work.right - pixels(200));
    y = std::clamp(last->y, (int)work.top, (int)work.bottom - pixels(52));
  }
  SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_FRAMECHANGED | SWP_NOZORDER);
  return hwnd;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
  // One som at a time: a second launch brings the running window forward. One trying out another profile
  // (SOM_PROFILE_DIR) runs beside it.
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
  (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  WNDCLASSEXW wc{sizeof wc};
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hIcon = wc.hIconSm = LoadIconW(instance, MAKEINTRESOURCEW(1));
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = CreateSolidBrush(ToColorRef(som::look::kBg)); // no white flash before the first frame
  wc.lpszClassName = kClassName;
  RegisterClassExW(&wc);
  const std::optional<som::Settings::Place> last = som::LoadSettings().window;
  HWND hwnd = Open(instance, last);
  if (!hwnd || !MakeDevice(hwnd)) {
    MessageBoxW(hwnd, L"som needs DirectX 11 graphics to run.", L"som", MB_ICONERROR);
    return 1;
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;
  ImGui_ImplWin32_Init(hwnd);
  ImGui_ImplDX11_Init(g_device.Get(), g_context.Get());
  const std::wstring fonts = som::ExeDir() + L"\\fonts";
  som::gpu::Init(g_device.Get(), g_context.Get());
  som::type::Init(fonts);
  ui::Init(fonts);
  ui::SetScale(g_dpi);
  ReadMotionSetting();

  som::async::SetWaker([hwnd] { PostMessageW(hwnd, kWake, 0, 0); });
  som::net::Init();
  g_app = std::make_unique<som::AppModel>();
  ui::SetAccent(som::look::AccentNamed(g_app->settings.accent));
  som::artwork::Init(g_device.Get());
  som::artwork::SetCovers([](std::string id, int size) { return g_app->musicServer.CoverArt(std::move(id), size); });
  g_app->onServerChanged = [] { som::artwork::ForgetCovers(); };
  som::update::Init(g_app->settings.autoUpdate);

  ui::Host host;
  host.minimize = [hwnd] { ShowWindow(hwnd, SW_MINIMIZE); };
  host.toggleMaximize = [hwnd] { ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE); };
  host.close = [hwnd] { PostMessageW(hwnd, WM_CLOSE, 0, 0); };
  // Not within a frame, as it resizes the window.
  host.toggleFullScreen = [hwnd] { som::async::Post([hwnd] { ToggleFullScreen(hwnd); }); };
  host.open = [](const std::string& url) { ShellExecuteW(nullptr, L"open", som::Widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
  g_window = std::make_unique<ui::Window>(*g_app, std::move(host));
  g_controls = som::MakeSystemControls(hwnd);
  if (g_controls) g_nowPlaying = std::make_unique<som::NowPlaying>(g_app->player, *g_controls, som::artwork::Fetch);
  const HPOWERNOTIFY power = RegisterPowerSettingNotification(hwnd, &GUID_POWER_SAVING_STATUS, DEVICE_NOTIFY_WINDOW_HANDLE);

  ShowWindow(hwnd, showCommand == SW_SHOWMINIMIZED ? SW_SHOWMINIMIZED : last && last->maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
  UpdateWindow(hwnd);
  Run(hwnd);

  if (power) UnregisterPowerSettingNotification(power);
  som::async::SetWaker({});
  g_nowPlaying.reset();
  g_controls.reset();
  g_window.reset();
  g_app.reset();
  som::net::Shutdown();
  som::artwork::Shutdown();
  ui::Shutdown();
  som::type::Shutdown();
  som::gpu::Shutdown();
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  g_target.Reset();
  g_swapChain.Reset();
  g_context.Reset();
  g_device.Reset();
  CoUninitialize();
  if (mutex) CloseHandle(mutex);
  return 0;
}
