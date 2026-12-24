#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace som {

// Tells som when the PC moves to another network: Wi-Fi to a cable, one Wi-Fi network to another, a VPN coming
// up. The music server's home and away addresses are chosen afresh then, rather than only when som comes back to
// the front, so a laptop that leaves home while playing keeps playing.
//
// Only changes count: the first report, and repeats of the same network, are ignored. Requests that were waiting
// for a connection carry on at any report of one.
class NetworkWatch {
public:
  // What identifies a network well enough to notice a move: whether there is one, how the PC reaches it, and
  // through which gateways.
  struct Signature {
    bool connected = false;
    std::vector<std::string> interfaces, gateways; // the preferred interface first
    bool operator==(const Signature&) const = default;
    static Signature Now(); // takes a moment: not on the UI thread
  };

  explicit NetworkWatch(std::function<void()> onChange);
  ~NetworkWatch();
  NetworkWatch(const NetworkWatch&) = delete;

  void Start(); // listens to Windows
  void Saw(Signature now);

private:
  struct Listener;
  void Look();
  std::function<void()> onChange_;
  std::optional<Signature> last_;
  bool looking_ = false, again_ = false;
  std::shared_ptr<NetworkWatch*> self_ = std::make_shared<NetworkWatch*>(this);
  std::unique_ptr<Listener> listener_;
};

} // namespace som
