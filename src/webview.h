#pragma once
#include <windows.h>
#include <wrl.h>
#include <functional>
#include <string>
#include "WebView2.h"

namespace som {

// Hosts the official YouTube IFrame player (through the jume @vufh/youtube-player wrapper) in an
// embedded WebView2. The page and the native UI talk only through JSON web messages.
class PlayerHost {
public:
  using MessageFn = std::function<void(const std::string& json)>;

  // Asynchronous: messages start arriving once the page reports {"ev":"ready"}.
  void Create(HWND parent, const std::wstring& webRoot, const std::wstring& dataDir, MessageFn onMessage);
  void SetBounds(const RECT& bounds);
  void Send(const std::string& json);
  void Close();

private:
  void Fail(const char* message);
  void OpenExternally(const wchar_t* uri);

  Microsoft::WRL::ComPtr<ICoreWebView2Environment> env_;
  Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
  Microsoft::WRL::ComPtr<ICoreWebView2> view_;
  MessageFn onMessage_;
  std::wstring webRoot_;
  RECT bounds_{};
};

} // namespace som
