#include "net.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <objbase.h>
#include <winhttp.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include "http_cache.h"
#include "util.h"

namespace som::net {
namespace {

struct Policy {
  double idle;  // seconds without progress
  double total; // seconds in all; 0 for no limit
  bool redirects, cookies, waits, cache, decompress;
};

const Policy& PolicyFor(Client client) {
  static const Policy general{20, 40, true, true, true, true, true};
  static const Policy server{4, 8, false, false, false, false, true};
  static const Policy account{15, 30, false, false, false, false, true};
  static const Policy stream{15, 0, false, false, false, false, false};
  static const Policy download{30, 0, true, false, false, false, false};
  switch (client) {
    case Client::MusicServer: return server;
    case Client::Account: return account;
    case Client::MusicStream: return stream;
    case Client::Download: return download;
    default: return general;
  }
}

constexpr int kClients = 5;
constexpr DWORD kConnectionsPerServer = 6;
constexpr size_t kChunk = 64 * 1024;
constexpr size_t kMaxBody = 256u << 20;
constexpr int kDecoders = 3;

struct Transfer {
  Id id = 0;
  Client client = Client::General;
  Request request;
  Callback done, onWorker;
  uint64_t era = async::Era();
  std::shared_ptr<Sink> sink;

  std::recursive_mutex mutex; // WinHTTP may call back on the thread that called it
  Response response;
  HINTERNET connection = nullptr, handle = nullptr;
  int attempt = 0; // callbacks from an earlier try are ignored
  bool finished = false, parked = false, paused = false;
  bool begun = false; // has left the queue for a connection; only then can it stall
  bool calling = false; // inside a WinHTTP call, which may complete before it returns
  DWORD callThread = 0;
  int64_t completedNow = -1;
  double started = 0, progress = 0;
  std::string cacheKey;
  std::optional<cache::Entry> stale; // being checked with the server
  std::vector<char> buffer;
};

using TransferPtr = std::shared_ptr<Transfer>;

struct Context { // one per WinHTTP request, freed when it says it is closing
  TransferPtr transfer;
  int attempt;
};

HINTERNET g_sessions[kClients] = {};
// Guards the table and the flags below. A transfer may be locked by whoever takes this one, since WinHTTP can answer
// inside a call made for it; so nobody holding this one may wait for a transfer.
std::mutex g_mutex;
std::unordered_map<Id, TransferPtr> g_active;
Id g_nextId = 1;
std::condition_variable g_deadlines;
bool g_started = false, g_recheck = false; // a deadline may be sooner than DeadlineThread knows
std::atomic<bool> g_stopping{false};

std::mutex g_workMutex;
std::condition_variable g_workReady;
std::deque<std::function<void()>> g_work;

void Start(const TransferPtr& t);

void RecheckDeadlines() {
  {
    std::lock_guard lock(g_mutex);
    g_recheck = true;
  }
  g_deadlines.notify_one();
}

std::vector<TransferPtr> Active() {
  std::lock_guard lock(g_mutex);
  std::vector<TransferPtr> out;
  out.reserve(g_active.size());
  for (const auto& [id, t] : g_active) out.push_back(t);
  return out;
}

Error ErrorFrom(DWORD code) {
  switch (code) {
    case ERROR_WINHTTP_TIMEOUT: return Error::TimedOut;
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return Error::CannotResolve;
    case ERROR_WINHTTP_CANNOT_CONNECT: return Error::CannotConnect;
    case ERROR_WINHTTP_CONNECTION_ERROR: case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: case ERROR_WINHTTP_RESEND_REQUEST:
      return Error::ConnectionLost;
    case ERROR_WINHTTP_SECURE_FAILURE: case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED: case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
      return Error::Secure;
    case ERROR_WINHTTP_INVALID_URL: case ERROR_WINHTTP_UNRECOGNIZED_SCHEME: return Error::BadUrl;
    case ERROR_WINHTTP_OPERATION_CANCELLED: return Error::Cancelled;
    default: return Error::Other;
  }
}

bool NeedsConnection(Error e) { return e == Error::CannotResolve || e == Error::CannotConnect || e == Error::Offline; }

void Enqueue(std::function<void()> work) {
  {
    std::lock_guard lock(g_workMutex);
    g_work.push_back(std::move(work));
  }
  g_workReady.notify_one();
}

void WorkerThread() {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED); // pictures are decoded with WIC here
  for (;;) {
    std::function<void()> work;
    {
      std::unique_lock lock(g_workMutex);
      g_workReady.wait(lock, [] { return g_stopping || !g_work.empty(); });
      if (g_stopping) break;
      work = std::move(g_work.front());
      g_work.pop_front();
    }
    work();
  }
  CoUninitialize();
}

void CloseHandles(HINTERNET handle, HINTERNET connection) {
  if (handle) WinHttpCloseHandle(handle);
  if (connection) WinHttpCloseHandle(connection);
}

// Whether a connection there is refused by this PC rather than by the other end, which WinHTTP can't
// say: a firewall's answer comes at once and has a code of its own.
bool BlockedHere(const std::string& url) {
  const std::wstring wide = Widen(url);
  URL_COMPONENTS parts{sizeof parts};
  parts.dwHostNameLength = (DWORD)-1;
  if (!WinHttpCrackUrl(wide.c_str(), (DWORD)wide.size(), 0, &parts) || !parts.lpszHostName) return false;
  std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
  if (host.size() > 2 && host.front() == L'[') host = host.substr(1, host.size() - 2);
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data)) return false;
  bool blocked = false;
  ADDRINFOW hints{}, *found = nullptr;
  hints.ai_socktype = SOCK_STREAM;
  if (GetAddrInfoW(host.c_str(), std::to_wstring(parts.nPort).c_str(), &hints, &found) == 0 && found) {
    const SOCKET s = socket(found->ai_family, SOCK_STREAM, IPPROTO_TCP);
    if (s != INVALID_SOCKET) {
      u_long on = 1;
      ioctlsocket(s, FIONBIO, &on);
      if (connect(s, found->ai_addr, (int)found->ai_addrlen) == SOCKET_ERROR) {
        int code = WSAGetLastError();
        if (code == WSAEWOULDBLOCK) {
          WSAPOLLFD poll{s, POLLWRNORM, 0};
          int size = sizeof code;
          if (WSAPoll(&poll, 1, 250) <= 0 || getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&code, &size)) code = 0;
        }
        blocked = code == WSAEACCES;
      }
      closesocket(s);
    }
    FreeAddrInfoW(found);
  }
  WSACleanup();
  return blocked;
}

// Tells whoever asked how it went.
void Conclude(const TransferPtr& t, Error error) {
  {
    std::lock_guard lock(g_mutex);
    g_active.erase(t->id);
  }
  if (t->sink) { t->sink->OnDone(error); return; }

  Response& r = t->response;
  r.error = error;
  if (error != Error::None) { r.status = 0; r.body.clear(); r.headers.clear(); }
  const bool store = error == Error::None && !t->cacheKey.empty();
  const auto deliver = [t] {
    if (t->done) async::Post([t] { t->done(t->response); }, t->era);
  };
  if (!store && !t->onWorker) { deliver(); return; }
  Enqueue([t, store, deliver] {
    if (store) {
      if (t->response.status == 304 && t->stale) {
        cache::Refresh(t->cacheKey, *t->stale, t->response.headers);
        t->response.status = 200;
        t->response.body = std::move(t->stale->body);
      } else if (t->response.status == 200) {
        cache::Store(t->cacheKey, t->response.headers, t->response.body);
      }
    }
    if (t->onWorker) t->onWorker(t->response);
    deliver();
  });
}

// Hands the outcome over, once. A request that found no network
// may instead be put aside until there is one, unless it is `final`.
void Finish(const TransferPtr& t, Error error, bool final = false) {
  HINTERNET handle = nullptr, connection = nullptr;
  bool park = false;
  {
    std::lock_guard lock(t->mutex);
    if (t->finished) return;
    if (NeedsConnection(error) && !HasNetwork()) {
      error = Error::Offline;
      park = !final && !t->sink && PolicyFor(t->client).waits;
    }
    handle = std::exchange(t->handle, nullptr);
    connection = std::exchange(t->connection, nullptr);
    if (park) { ++t->attempt; t->parked = true; }
    else t->finished = true;
  }
  CloseHandles(handle, connection);
  if (park) return RecheckDeadlines();
  if (error == Error::CannotConnect && (t->client == Client::MusicServer || t->client == Client::MusicStream)) {
    Enqueue([t] { Conclude(t, BlockedHere(t->request.url) ? Error::Blocked : Error::CannotConnect); });
    return;
  }
  Conclude(t, error);
}

void ReadHead(Transfer& t) {
  DWORD status = 0, size = sizeof status;
  WinHttpQueryHeaders(t.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                      WINHTTP_NO_HEADER_INDEX);
  t.response.status = (int)status;
  t.response.headers.clear();
  size = 0;
  WinHttpQueryHeaders(t.handle, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size, WINHTTP_NO_HEADER_INDEX);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) return;
  std::wstring raw(size / sizeof(wchar_t), L'\0');
  if (!WinHttpQueryHeaders(t.handle, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw.data(), &size, WINHTTP_NO_HEADER_INDEX)) return;
  const std::string text = Narrow(std::wstring_view(raw).substr(0, size / sizeof(wchar_t)));
  size_t at = text.find("\r\n"); // the status line
  while (at != std::string::npos) {
    at += 2;
    const size_t end = text.find("\r\n", at);
    const std::string line = text.substr(at, end == std::string::npos ? end : end - at);
    if (const size_t colon = line.find(':'); colon != std::string::npos && colon > 0) {
      size_t value = colon + 1;
      while (value < line.size() && (line[value] == ' ' || line[value] == '\t')) ++value;
      t.response.headers.emplace_back(line.substr(0, colon), line.substr(value));
    }
    at = end;
  }
}

enum class Next { Read, Wait, Done };

Next Took(Transfer& t, DWORD bytes, Error& error) {
  t.progress = async::Now();
  if (bytes == 0) return Next::Done;
  if (t.sink) {
    switch (t.sink->OnData(t.buffer.data(), bytes)) {
      case Sink::Flow::Pause: t.paused = true; return Next::Wait;
      case Sink::Flow::Stop: error = Error::Cancelled; return Next::Done;
      default: return Next::Read;
    }
  }
  if (t.response.body.size() + bytes > kMaxBody) { error = Error::Other; return Next::Done; }
  t.response.body.append(t.buffer.data(), bytes);
  return Next::Read;
}

// Makes a WinHTTP call that finishes with a byte count. The count when it finished at once, on this
// thread; -1 when OnStatus will be told later; -2 when it failed.
int64_t Call(Transfer& t, Error& error, const std::function<BOOL()>& call) {
  t.calling = true;
  t.callThread = GetCurrentThreadId();
  t.completedNow = -1;
  const BOOL ok = call();
  const DWORD code = ok ? 0 : GetLastError();
  t.calling = false;
  if (!ok) { error = ErrorFrom(code); return -2; }
  return t.completedNow;
}

// Reads until WinHTTP has to wait, starting with `available` bytes if some are known to be here. It
// asks how much has arrived before each read, because a read alone waits to fill its whole buffer: a
// slow stream would look stalled. A loop rather than recursion, since data already here completes at
// once and a large file would run out of stack. True when the transfer is over.
bool Read(Transfer& t, Error& error, int64_t available = -1) {
  for (;;) {
    if (available < 0) available = Call(t, error, [&] { return WinHttpQueryDataAvailable(t.handle, nullptr); });
    if (available == -2) return true;
    if (available == -1) return false;
    if (available == 0) return true; // the end
    const DWORD size = (DWORD)std::min<int64_t>(available, (int64_t)t.buffer.size());
    const int64_t read = Call(t, error, [&] { return WinHttpReadData(t.handle, t.buffer.data(), size, nullptr); });
    if (read == -2) return true;
    if (read == -1) return false;
    switch (Took(t, (DWORD)read, error)) {
      case Next::Done: return true;
      case Next::Wait: return false;
      case Next::Read: break;
    }
    available = -1;
  }
}

void CALLBACK OnStatus(HINTERNET, DWORD_PTR context, DWORD status, LPVOID info, DWORD length) {
  auto* ctx = reinterpret_cast<Context*>(context);
  if (!ctx) return;
  if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) { delete ctx; return; }
  const TransferPtr t = ctx->transfer;
  Error error = Error::None;
  bool over = false;
  {
    std::lock_guard lock(t->mutex);
    if (t->finished || t->attempt != ctx->attempt || !t->handle) return;
    switch (status) {
      case WINHTTP_CALLBACK_STATUS_RESOLVING_NAME:
      case WINHTTP_CALLBACK_STATUS_CONNECTING_TO_SERVER:
      case WINHTTP_CALLBACK_STATUS_SENDING_REQUEST:
        if (t->begun) return;
        t->begun = true;
        t->progress = async::Now();
        RecheckDeadlines();
        return;
      case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        t->progress = async::Now();
        if (!WinHttpReceiveResponse(t->handle, nullptr)) { error = ErrorFrom(GetLastError()); over = true; }
        break;
      case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: {
        t->progress = async::Now();
        ReadHead(*t);
        const auto flow = t->sink ? t->sink->OnHeaders(t->response) : Sink::Flow::Continue;
        if (flow == Sink::Flow::Stop) { error = Error::Cancelled; over = true; }
        else if (flow == Sink::Flow::Pause) t->paused = true;
        else over = Read(*t, error);
        break;
      }
      case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE: {
        const DWORD available = *reinterpret_cast<DWORD*>(info);
        if (t->calling && t->callThread == GetCurrentThreadId()) { t->completedNow = available; return; }
        over = Read(*t, error, available);
        break;
      }
      case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
        if (t->calling && t->callThread == GetCurrentThreadId()) { t->completedNow = length; return; }
        switch (Took(*t, length, error)) {
          case Next::Done: over = true; break;
          case Next::Wait: break;
          case Next::Read: over = Read(*t, error); break;
        }
        break;
      case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
        error = ErrorFrom(reinterpret_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError);
        if (error == Error::None) error = Error::Other;
        over = true;
        break;
      default: return;
    }
  }
  if (over) Finish(t, error);
}

void Start(const TransferPtr& t) {
  const Policy& policy = PolicyFor(t->client);
  const std::wstring url = Widen(t->request.url);
  URL_COMPONENTS parts{sizeof parts};
  parts.dwSchemeLength = parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = (DWORD)-1;
  HINTERNET session = g_sessions[(int)t->client];
  if (!session) return Finish(t, Error::Other);
  if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &parts) || !parts.lpszHostName || parts.dwHostNameLength == 0 ||
      (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS)) return Finish(t, Error::BadUrl);
  const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
  std::wstring object(parts.lpszUrlPath ? parts.lpszUrlPath : L"", parts.lpszUrlPath ? parts.dwUrlPathLength : 0);
  if (parts.lpszExtraInfo) object.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
  if (const size_t hash = object.find(L'#'); hash != std::wstring::npos) object.resize(hash);
  if (object.empty() || object[0] != L'/') object.insert(0, L"/");
  const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;

  std::wstring headers;
  for (const auto& [name, value] : t->request.headers) {
    // A line break in a value would let it add headers of its own.
    if ((name + value).find_first_of("\r\n") != std::string::npos) return Finish(t, Error::BadUrl);
    headers += Widen(name) + L": " + Widen(value) + L"\r\n";
  }
  if (t->stale) {
    if (!t->stale->etag.empty()) headers += L"If-None-Match: " + Widen(t->stale->etag) + L"\r\n";
    else if (!t->stale->modified.empty()) headers += L"If-Modified-Since: " + Widen(t->stale->modified) + L"\r\n";
  }

  Error error = Error::None;
  bool failed = false;
  {
    std::lock_guard lock(t->mutex);
    if (t->finished) return;
    t->parked = t->begun = false;
    t->progress = async::Now();
    ++t->attempt;
    t->response = {};
    t->connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
    t->handle = t->connection ? WinHttpOpenRequest(t->connection, Widen(t->request.method).c_str(), object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                   WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0)
                              : nullptr;
    if (!t->handle) {
      error = ErrorFrom(GetLastError());
      failed = true;
    } else {
      DWORD disable = WINHTTP_DISABLE_AUTHENTICATION; // Windows' own sign-in is never offered to a server
      if (!policy.cookies) disable |= WINHTTP_DISABLE_COOKIES;
      if (!policy.redirects) disable |= WINHTTP_DISABLE_REDIRECTS;
      WinHttpSetOption(t->handle, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof disable);
      auto* context = new Context{t, t->attempt};
      DWORD_PTR value = reinterpret_cast<DWORD_PTR>(context);
      if (!WinHttpSetOption(t->handle, WINHTTP_OPTION_CONTEXT_VALUE, &value, sizeof value)) {
        delete context;
        error = Error::Other;
        failed = true;
      } else if (!WinHttpSendRequest(t->handle, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : (DWORD)-1L,
                                     t->request.body.empty() ? WINHTTP_NO_REQUEST_DATA : t->request.body.data(), (DWORD)t->request.body.size(),
                                     (DWORD)t->request.body.size(), value)) {
        error = ErrorFrom(GetLastError());
        failed = true;
      }
    }
  }
  if (failed) Finish(t, error);
  else RecheckDeadlines();
}

// One thread keeps every request's time, so none depends on the UI thread being free.
void DeadlineThread() {
  while (!g_stopping) {
    const double now = async::Now();
    double next = now + 3600;
    std::vector<TransferPtr> late;
    for (const TransferPtr& t : Active()) {
      const Policy& policy = PolicyFor(t->client);
      std::lock_guard inner(t->mutex);
      double due = policy.total > 0 ? t->started + policy.total : now + 3600;
      if (t->begun && !t->paused && !t->parked) due = std::min(due, t->progress + (t->request.timeout > 0 ? t->request.timeout : policy.idle));
      if (due <= now) late.push_back(t);
      else next = std::min(next, due);
    }
    for (const auto& t : late) {
      bool parked;
      { std::lock_guard inner(t->mutex); parked = t->parked; }
      Finish(t, parked ? Error::Offline : Error::TimedOut, true);
    }
    if (!late.empty()) continue;
    // Sooner than strictly needed at times: progress moves a deadline without waking this thread.
    std::unique_lock lock(g_mutex);
    g_deadlines.wait_for(lock, std::chrono::duration<double>(std::max(0.01, next - now)), [] { return g_recheck || g_stopping; });
    g_recheck = false;
  }
}

} // namespace

std::string Response::Header(std::string_view name) const {
  for (const auto& [key, value] : headers)
    if (key.size() == name.size() && _strnicmp(key.data(), name.data(), name.size()) == 0) return value;
  return {};
}

void Init() {
  std::lock_guard lock(g_mutex);
  if (g_started) return;
  g_started = true;
  g_stopping = false;
  const std::wstring agent = L"som-desktop/" + Widen(SOM_VERSION);
  for (int i = 0; i < kClients; ++i) {
    HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (!session) session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (!session) continue;
    WinHttpSetTimeouts(session, 0, 0, 0, 0); // DeadlineThread keeps the time
    if (PolicyFor((Client)i).decompress) {
      DWORD decompression = WINHTTP_DECOMPRESSION_FLAG_ALL;
      WinHttpSetOption(session, WINHTTP_OPTION_DECOMPRESSION, &decompression, sizeof decompression);
    }
    if (i != (int)Client::MusicStream && i != (int)Client::Download) {
      DWORD protocols = WINHTTP_PROTOCOL_FLAG_HTTP2;
      WinHttpSetOption(session, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &protocols, sizeof protocols);
    }
    DWORD connections = kConnectionsPerServer;
    WinHttpSetOption(session, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &connections, sizeof connections);
    WinHttpSetStatusCallback(session, OnStatus, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES |
                                                WINHTTP_CALLBACK_FLAG_RESOLVE_NAME | WINHTTP_CALLBACK_FLAG_CONNECT_TO_SERVER |
                                                WINHTTP_CALLBACK_FLAG_SEND_REQUEST, 0);
    g_sessions[i] = session;
  }
  std::thread(DeadlineThread).detach();
  for (int i = 0; i < kDecoders; ++i) std::thread(WorkerThread).detach();
}

void Shutdown() {
  // Threads and requests under way are left to end with the process.
  g_stopping = true;
  g_deadlines.notify_all();
  g_workReady.notify_all();
}

static TransferPtr Make(Client client, Request request) {
  Init();
  auto t = std::make_shared<Transfer>();
  t->client = client;
  t->request = std::move(request);
  t->buffer.resize(kChunk);
  t->started = t->progress = async::Now();
  return t;
}

static Id Begin(const TransferPtr& t) {
  {
    std::lock_guard lock(g_mutex);
    t->id = g_nextId++;
    g_active.emplace(t->id, t);
  }
  const Policy& policy = PolicyFor(t->client);
  if (!policy.cache || t->sink || t->request.method != "GET" || !t->request.headers.empty()) {
    Start(t);
    return t->id;
  }
  // The disk is read on a worker, never on the UI thread.
  Enqueue([t] {
    t->cacheKey = cache::Key(t->request.url);
    if (auto entry = cache::Load(t->cacheKey)) {
      if (entry->fresh) {
        {
          std::lock_guard lock(t->mutex);
          if (t->finished) return;
          t->response.status = 200;
          t->response.body = std::move(entry->body);
        }
        t->cacheKey.clear(); // already stored
        Finish(t, Error::None);
        return;
      }
      if (!entry->etag.empty() || !entry->modified.empty()) t->stale = std::move(entry);
    }
    Start(t);
  });
  return t->id;
}

Id Send(Client client, Request request, Callback done, Callback onWorker) {
  const TransferPtr t = Make(client, std::move(request));
  t->done = std::move(done);
  t->onWorker = std::move(onWorker);
  return Begin(t);
}

Id Stream(Client client, Request request, std::shared_ptr<Sink> sink) {
  const TransferPtr t = Make(client, std::move(request));
  t->sink = std::move(sink);
  return Begin(t);
}

static TransferPtr Find(Id id) {
  std::lock_guard lock(g_mutex);
  const auto it = g_active.find(id);
  return it == g_active.end() ? nullptr : it->second;
}

void Cancel(Id id) {
  if (const TransferPtr t = Find(id)) Finish(t, Error::Cancelled);
}

void Resume(Id id) {
  const TransferPtr t = Find(id);
  if (!t) return;
  Error error = Error::None;
  bool over = false;
  {
    std::lock_guard lock(t->mutex);
    if (t->finished || !t->paused || !t->handle) return;
    t->paused = false;
    t->progress = async::Now();
    over = Read(*t, error);
  }
  RecheckDeadlines();
  if (over) Finish(t, error);
}

Task<Response> Fetch(Client client, Request request, CancelToken cancel) {
  async::Promise<Response> promise;
  const Id id = Send(client, std::move(request), [promise](Response& r) { promise.Resolve(std::move(r)); });
  cancel.OnCancel([id] { Cancel(id); });
  return promise.GetTask();
}

bool HasNetwork() {
  using Hint = DWORD(WINAPI*)(NL_NETWORK_CONNECTIVITY_HINT*);
  static const Hint hint = [] {
    HMODULE lib = LoadLibraryExW(L"iphlpapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return lib ? reinterpret_cast<Hint>(GetProcAddress(lib, "GetNetworkConnectivityHint")) : nullptr;
  }();
  NL_NETWORK_CONNECTIVITY_HINT now{};
  if (!hint || hint(&now) != NO_ERROR) return true;
  return now.ConnectivityLevel != NetworkConnectivityLevelHintNone;
}

void NetworkChanged() {
  for (const TransferPtr& t : Active()) {
    bool parked;
    {
      std::lock_guard lock(t->mutex);
      parked = t->parked && !t->finished;
    }
    if (parked) Start(t);
  }
}

std::string UrlEncode(std::string_view s) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
    if (plain) out += (char)c;
    else { out += '%'; out += kHex[c >> 4]; out += kHex[c & 15]; }
  }
  return out;
}

} // namespace som::net
