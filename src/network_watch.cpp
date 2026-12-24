#include "network_watch.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <algorithm>
#include <atomic>
#include "async.h"
#include "net.h"

namespace som {
namespace {

std::string Text(const SOCKET_ADDRESS& address) {
  char out[NI_MAXHOST]{};
  if (address.lpSockaddr->sa_family == AF_INET) inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(address.lpSockaddr)->sin_addr, out, sizeof out);
  else if (address.lpSockaddr->sa_family == AF_INET6) inet_ntop(AF_INET6, &reinterpret_cast<const sockaddr_in6*>(address.lpSockaddr)->sin6_addr, out, sizeof out);
  return out;
}

// One that can be used, and reaches further than the cable: Windows gives itself a 169.254 address when nobody else
// does, and a new address can't be used until it is known to be nobody else's.
bool Usable(const IP_ADAPTER_UNICAST_ADDRESS& address) {
  if (address.DadState != IpDadStatePreferred) return false;
  const sockaddr* a = address.Address.lpSockaddr;
  if (a->sa_family == AF_INET) {
    const auto& b = reinterpret_cast<const sockaddr_in*>(a)->sin_addr.S_un.S_un_b;
    return !(b.s_b1 == 169 && b.s_b2 == 254);
  }
  return a->sa_family == AF_INET6 && !IN6_IS_ADDR_LINKLOCAL(&reinterpret_cast<const sockaddr_in6*>(a)->sin6_addr);
}

} // namespace

NetworkWatch::Signature NetworkWatch::Signature::Now() {
  constexpr ULONG kFlags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
  std::vector<uint64_t> memory(2048); // 16 KB, as Microsoft advises to start with
  ULONG result = ERROR_BUFFER_OVERFLOW;
  for (int tries = 0; tries < 4 && result == ERROR_BUFFER_OVERFLOW; ++tries) {
    ULONG size = (ULONG)(memory.size() * 8);
    result = GetAdaptersAddresses(AF_UNSPEC, kFlags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data()), &size);
    if (result == ERROR_BUFFER_OVERFLOW) memory.resize(size / 8 + 512);
  }
  Signature out;
  if (result != NO_ERROR) return out;
  // In the order Windows prefers them.
  for (const auto* a = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(memory.data()); a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
    bool usable = false;
    for (const auto* u = a->FirstUnicastAddress; u && !usable; u = u->Next) usable = Usable(*u);
    if (!usable) continue;
    out.interfaces.push_back(std::to_string(a->IfType) + "/" + a->AdapterName);
    for (const auto* g = a->FirstGatewayAddress; g; g = g->Next) out.gateways.push_back(Text(g->Address));
  }
  out.connected = !out.interfaces.empty();
  std::ranges::sort(out.gateways);
  return out;
}

// What Windows calls, on threads of its own.
struct NetworkWatch::Listener {
  std::weak_ptr<NetworkWatch*> watch;
  std::atomic<bool> told{false}; // and the UI thread hasn't looked yet: these come in bursts
  HANDLE addresses = nullptr, routes = nullptr, hint = nullptr;

  void Changed() {
    if (told.exchange(true)) return;
    async::Post([watch = watch] { if (const auto w = watch.lock()) (*w)->Look(); });
  }
  static void WINAPI OnAddress(void* self, MIB_UNICASTIPADDRESS_ROW*, MIB_NOTIFICATION_TYPE) { static_cast<Listener*>(self)->Changed(); }
  static void WINAPI OnRoute(void* self, MIB_IPFORWARD_ROW2*, MIB_NOTIFICATION_TYPE) { static_cast<Listener*>(self)->Changed(); }
  static void WINAPI OnHint(void* self, NL_NETWORK_CONNECTIVITY_HINT) { static_cast<Listener*>(self)->Changed(); }

  explicit Listener(std::weak_ptr<NetworkWatch*> w) : watch(std::move(w)) {
    NotifyUnicastIpAddressChange(AF_UNSPEC, OnAddress, this, FALSE, &addresses);
    NotifyRouteChange2(AF_UNSPEC, OnRoute, this, FALSE, &routes);
    // From Windows 10 2004: when it finds that there is a connection after all, or none any more.
    using Notify = DWORD(WINAPI*)(PNETWORK_CONNECTIVITY_HINT_CHANGE_CALLBACK, PVOID, BOOLEAN, PHANDLE);
    if (const HMODULE lib = LoadLibraryExW(L"iphlpapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
      if (const auto notify = reinterpret_cast<Notify>(GetProcAddress(lib, "NotifyNetworkConnectivityHintChange"))) notify(OnHint, this, FALSE, &hint);
  }
  // Waits for a call under way, which needs nothing from this thread.
  ~Listener() {
    for (const HANDLE h : {addresses, routes, hint}) if (h) CancelMibChangeNotify2(h);
  }
};

NetworkWatch::NetworkWatch(std::function<void()> onChange) : onChange_(std::move(onChange)) {}
NetworkWatch::~NetworkWatch() = default;

void NetworkWatch::Start() {
  if (listener_) return;
  listener_ = std::make_unique<Listener>(self_);
  Look();
}

void NetworkWatch::Look() {
  if (listener_) listener_->told = false;
  if (looking_) { again_ = true; return; }
  looking_ = true;
  async::Spawn([this, self = std::weak_ptr<NetworkWatch*>(self_)]() -> Task<void> {
    for (;;) {
      Signature now = co_await async::OnWorker([] { return Signature::Now(); });
      if (self.expired()) co_return;
      if (net::HasNetwork()) net::NetworkChanged();
      Saw(std::move(now));
      if (self.expired() || !std::exchange(again_, false)) break;
    }
    if (!self.expired()) looking_ = false;
  });
}

void NetworkWatch::Saw(Signature now) {
  const bool changed = last_ && *last_ != now, connected = now.connected;
  last_ = std::move(now);
  // Nothing to ask while there is no network at all; the next change brings one.
  if (changed && connected) onChange_();
}

} // namespace som
