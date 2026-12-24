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
// POST with a JSON body and Content-Type header; the reply is delivered like a GET's.
// `headers` adds more request headers, each "Name: value" and separated by "\r\n".
void Post(std::string url, std::string body, Callback done, bool urgent = false, std::string headers = {});
void Pump();
void Shutdown();

std::string UrlEncode(std::string_view s);

// som's API origin. SOM_API_BASE points the app at another deployment (a preview, or `vercel dev`).
std::string ApiBase();

// The Supabase project that holds som's user accounts. SOM_SUPABASE_URL and SOM_SUPABASE_ANON_KEY
// override the built-in values; the anon key is a public client key, safe to ship in the app.
std::string SupabaseUrl();
std::string SupabaseAnonKey();

} // namespace som::net
