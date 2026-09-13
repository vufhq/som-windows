#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <string_view>

// Background HTTP GETs: WinHTTP on a small worker pool. Completions run on the UI thread in Pump(),
// and each one posts `wakeMessage` so an idle render loop wakes up to show the result.
namespace som::net {

struct Response {
  int status = 0; // HTTP status; 0 when the request never completed
  std::string body;
};
using Callback = std::function<void(Response&)>;

void Init(HWND wake, UINT wakeMessage);
// `onWorker` runs first on the worker thread (for image decoding); `done` then runs in Pump().
// `urgent` requests jump ahead of queued ones, so API calls never wait behind artwork.
void Get(std::string url, Callback done, Callback onWorker = {}, bool urgent = false);
void Pump();
void Shutdown();

std::string UrlEncode(std::string_view s);

} // namespace som::net
