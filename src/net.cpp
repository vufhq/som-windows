#include "net.h"
#include <objbase.h>
#include <winhttp.h>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>
#include "util.h"

namespace som::net {
namespace {

struct Job {
  std::string url;
  std::string method, body; // POST when method is set
  Callback done, onWorker;
  std::string headers; // extra POST headers
};

struct Finished {
  Response response;
  Callback done;
};

constexpr int kWorkers = 6;

std::mutex g_jobsMutex;
std::condition_variable g_jobsReady;
std::deque<Job> g_jobs;
std::mutex g_finishedMutex;
std::vector<Finished> g_finished;
std::atomic<bool> g_stopping{false};
HINTERNET g_session = nullptr;
HWND g_wake = nullptr;
UINT g_wakeMessage = 0;

Response Fetch(const std::string& url, const std::string& method, const std::string& body, const std::string& extraHeaders) {
  Response r;
  const std::wstring wide = Widen(url);
  wchar_t host[256] = {}, path[4096] = {};
  URL_COMPONENTS parts{sizeof parts};
  parts.lpszHostName = host;
  parts.dwHostNameLength = (DWORD)std::size(host);
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = (DWORD)std::size(path);
  parts.dwExtraInfoLength = 1; // the query string follows the path in the original buffer
  if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts)) return r;
  std::wstring object(path, parts.dwUrlPathLength);
  if (parts.lpszExtraInfo) object.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

  const bool post = !method.empty();
  HINTERNET connection = WinHttpConnect(g_session, host, parts.nPort, 0);
  HINTERNET request = connection ? WinHttpOpenRequest(connection, post ? Widen(method).c_str() : L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                      WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                                 : nullptr;
  // Only the JSON API calls POST, and they all speak JSON.
  std::wstring postHeaders = L"Content-Type: application/json";
  if (!extraHeaders.empty()) postHeaders += L"\r\n" + Widen(extraHeaders);
  const wchar_t* headers = post ? postHeaders.c_str() : WINHTTP_NO_ADDITIONAL_HEADERS;
  if (request && WinHttpSendRequest(request, headers, post ? (DWORD)-1L : 0, post ? (LPVOID)body.data() : WINHTTP_NO_REQUEST_DATA,
                                    post ? (DWORD)body.size() : 0, post ? (DWORD)body.size() : 0, 0) &&
      WinHttpReceiveResponse(request, nullptr)) {
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    DWORD available = 0;
    bool complete = true;
    while (WinHttpQueryDataAvailable(request, &available)) {
      if (available == 0) break;
      const size_t old = r.body.size();
      r.body.resize(old + available);
      DWORD read = 0;
      if (!WinHttpReadData(request, r.body.data() + old, available, &read)) { complete = false; break; }
      r.body.resize(old + read);
      if (read == 0) break;
    }
    r.status = complete ? (int)status : 0;
  }
  if (request) WinHttpCloseHandle(request);
  if (connection) WinHttpCloseHandle(connection);
  return r;
}

void Worker() {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED); // artwork is decoded with WIC on these threads
  for (;;) {
    Job job;
    {
      std::unique_lock lock(g_jobsMutex);
      g_jobsReady.wait(lock, [] { return g_stopping || !g_jobs.empty(); });
      if (g_stopping) break;
      job = std::move(g_jobs.front());
      g_jobs.pop_front();
    }
    Response response = Fetch(job.url, job.method, job.body, job.headers);
    if (job.onWorker) job.onWorker(response);
    {
      std::lock_guard lock(g_finishedMutex);
      g_finished.push_back({std::move(response), std::move(job.done)});
    }
    if (g_wake) PostMessageW(g_wake, g_wakeMessage, 0, 0);
  }
  CoUninitialize();
}

} // namespace

void Init(HWND wake, UINT wakeMessage) {
  g_wake = wake;
  g_wakeMessage = wakeMessage;
  const std::wstring agent = L"som-desktop/" + Widen(SOM_VERSION);
  g_session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!g_session) g_session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!g_session) return;
  WinHttpSetTimeouts(g_session, 5000, 8000, 10000, 15000);
  DWORD decompression = WINHTTP_DECOMPRESSION_FLAG_ALL;
  WinHttpSetOption(g_session, WINHTTP_OPTION_DECOMPRESSION, &decompression, sizeof decompression);
  for (int i = 0; i < kWorkers; ++i) std::thread(Worker).detach();
}

void Get(std::string url, Callback done, Callback onWorker, bool urgent) {
  if (!g_session) {
    std::lock_guard lock(g_finishedMutex);
    g_finished.push_back({Response{}, std::move(done)});
    return;
  }
  {
    std::lock_guard lock(g_jobsMutex);
    Job job{std::move(url), "", "", std::move(done), std::move(onWorker)};
    if (urgent) g_jobs.push_front(std::move(job));
    else g_jobs.push_back(std::move(job));
  }
  g_jobsReady.notify_one();
}

void Post(std::string url, std::string body, Callback done, bool urgent, std::string headers) {
  if (!g_session) {
    std::lock_guard lock(g_finishedMutex);
    g_finished.push_back({Response{}, std::move(done)});
    return;
  }
  {
    std::lock_guard lock(g_jobsMutex);
    Job job{std::move(url), "POST", std::move(body), std::move(done), nullptr, std::move(headers)};
    if (urgent) g_jobs.push_front(std::move(job));
    else g_jobs.push_back(std::move(job));
  }
  g_jobsReady.notify_one();
}

void Pump() {
  std::vector<Finished> ready;
  {
    std::lock_guard lock(g_finishedMutex);
    ready.swap(g_finished);
  }
  for (Finished& f : ready)
    if (f.done) f.done(f.response);
}

void Shutdown() {
  // Workers may be mid-request; they are detached and end with the process.
  g_stopping = true;
  g_jobsReady.notify_all();
  g_wake = nullptr;
}

std::string UrlEncode(std::string_view s) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
    else { out += '%'; out += kHex[c >> 4]; out += kHex[c & 15]; }
  }
  return out;
}

static std::string EnvOr(const char* name, const char* fallback) {
  char buf[2048];
  size_t n = 0;
  if (getenv_s(&n, buf, sizeof buf, name) == 0 && n > 1) return buf;
  return fallback;
}

std::string ApiBase() { return EnvOr("SOM_API_BASE", "https://som.vufh.dev"); }

std::string SupabaseUrl() { return EnvOr("SOM_SUPABASE_URL", "https://zbacqoaewxrhkrbifqyb.supabase.co"); }

std::string SupabaseAnonKey() { return EnvOr("SOM_SUPABASE_ANON_KEY", "sb_publishable_DlhlSynpGOxaXcgv4D7tPw_pv5PR02D"); }

} // namespace som::net
