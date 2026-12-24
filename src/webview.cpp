#include "webview.h"
#include <shellapi.h>
#include "WebView2EnvironmentOptions.h"
#include "json.h"
#include "util.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;

namespace som {
namespace {
// A reserved .example host mapped onto the local web/ folder, so the page has a real https
// origin (and sends a referrer), which the YouTube embed requires.
constexpr wchar_t kHost[] = L"som-player.example";
constexpr wchar_t kPageUrl[] = L"https://som-player.example/player.html";
} // namespace

void PlayerHost::Create(HWND parent, const std::wstring& webRoot, const std::wstring& dataDir, MessageFn onMessage) {
  onMessage_ = std::move(onMessage);
  webRoot_ = webRoot;

  auto options = Make<CoreWebView2EnvironmentOptions>();
  // Playback is started from native controls, which the page cannot see as a user gesture.
  options->put_AdditionalBrowserArguments(L"--autoplay-policy=no-user-gesture-required");

  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, dataDir.c_str(), options.Get(),
    Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
      [this, parent](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
        if (FAILED(result) || !env) { Fail("Playback needs the Microsoft Edge WebView2 Runtime."); return S_OK; }
        env_ = env;
        env->CreateCoreWebView2Controller(parent, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
          [this](HRESULT result, ICoreWebView2Controller* controller) -> HRESULT {
            if (FAILED(result) || !controller) { Fail("The player could not start."); return S_OK; }
            controller_ = controller;
            controller_->get_CoreWebView2(&view_);

            ComPtr<ICoreWebView2Controller2> controller2;
            if (SUCCEEDED(controller_.As(&controller2))) controller2->put_DefaultBackgroundColor({255, 11, 11, 11});

            ComPtr<ICoreWebView2Settings> settings;
            view_->get_Settings(&settings);
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->put_IsStatusBarEnabled(FALSE);
            settings->put_IsZoomControlEnabled(FALSE);
#ifdef NDEBUG
            settings->put_AreDevToolsEnabled(FALSE);
#endif

            ComPtr<ICoreWebView2_3> view3;
            if (SUCCEEDED(view_.As(&view3)))
              view3->SetVirtualHostNameToFolderMapping(kHost, webRoot_.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);

            view_->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
              [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                LPWSTR json = nullptr;
                if (SUCCEEDED(args->get_WebMessageAsJson(&json)) && json) {
                  if (onMessage_) onMessage_(Narrow(json));
                  CoTaskMemFree(json);
                }
                return S_OK;
              }).Get(), nullptr);

            // Links inside the YouTube player (its logo, "Watch on YouTube") open in the browser.
            view_->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
              [this](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                LPWSTR uri = nullptr;
                if (SUCCEEDED(args->get_Uri(&uri)) && uri) { OpenExternally(uri); CoTaskMemFree(uri); }
                args->put_Handled(TRUE);
                return S_OK;
              }).Get(), nullptr);

            view_->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
              [this](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                LPWSTR uri = nullptr;
                if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
                  if (wcsncmp(uri, kPageUrl, wcslen(L"https://som-player.example/")) != 0) {
                    args->put_Cancel(TRUE);
                    OpenExternally(uri);
                  }
                  CoTaskMemFree(uri);
                }
                return S_OK;
              }).Get(), nullptr);

            view_->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
              [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
                COREWEBVIEW2_PROCESS_FAILED_KIND kind;
                args->get_ProcessFailedKind(&kind);
                if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED ||
                    kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE) {
                  if (onMessage_) onMessage_("{\"ev\":\"reloading\"}");
                  Fail("The player stopped unexpectedly. Reloading.");
                  if (view_) view_->Reload();
                } else if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
                  Fail("The player stopped unexpectedly. Restart som to continue.");
                }
                return S_OK;
              }).Get(), nullptr);

            // Like the live demo, the native artwork and transport are the visible player.
            // Keep its document active (hiding the controller can defer YouTube playback), while
            // placing the browser surface outside the client area so it cannot cover the UI.
            controller_->put_Bounds(RECT{-200, -200, 0, 0});
            controller_->put_IsVisible(TRUE);
            view_->Navigate(kPageUrl);
            return S_OK;
          }).Get());
        return S_OK;
      }).Get());

  if (FAILED(hr)) Fail("Playback needs the Microsoft Edge WebView2 Runtime.");
}

void PlayerHost::Send(const std::string& json) {
  if (view_) view_->PostWebMessageAsJson(Widen(json).c_str());
}

void PlayerHost::Close() {
  if (controller_) controller_->Close();
  controller_.Reset();
  view_.Reset();
  env_.Reset();
}

void PlayerHost::Fail(const char* message) {
  if (onMessage_) onMessage_(std::string("{\"ev\":\"error\",\"code\":\"host\",\"message\":") + json::Quote(message) + "}");
}

void PlayerHost::OpenExternally(const wchar_t* uri) {
  if (wcsncmp(uri, L"https://", 8) == 0) ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace som
