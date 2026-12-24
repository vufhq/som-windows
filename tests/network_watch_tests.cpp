#include "test.h"
#include "network_watch.h"

using namespace som;
using Seen = NetworkWatch::Signature;

TEST(network_watch, OnlyMovingToAnotherNetworkCounts) {
  int changes = 0;
  NetworkWatch watch([&] { ++changes; });
  const Seen home{true, {"71/wifi"}, {"192.168.1.1"}};
  watch.Saw(home); // the first report
  watch.Saw(home);
  CHECK_EQ(changes, 0);
  watch.Saw({true, {"71/wifi"}, {"10.0.0.1"}}); // another Wi-Fi network
  CHECK_EQ(changes, 1);
  watch.Saw({true, {"6/cable", "71/wifi"}, {"10.0.0.1"}});
  CHECK_EQ(changes, 2);
  watch.Saw({true, {"53/vpn", "6/cable", "71/wifi"}, {"10.0.0.1"}});
  CHECK_EQ(changes, 3);
}

TEST(network_watch, LosingTheNetworkAsksNothingUntilThereIsOneAgain) {
  int changes = 0;
  NetworkWatch watch([&] { ++changes; });
  const Seen home{true, {"71/wifi"}, {"192.168.1.1"}};
  watch.Saw(home);
  watch.Saw({});
  CHECK_EQ(changes, 0);
  watch.Saw(home); // perhaps another network that only looks the same
  CHECK_EQ(changes, 1);
}

TEST(network_watch, ThisPcCanBeAsked) {
  const Seen now = Seen::Now();
  CHECK(now.connected == !now.interfaces.empty());
  CHECK(now == Seen::Now());
  {
    int changes = 0;
    NetworkWatch watch([&] { ++changes; });
    watch.Start();
    test::Until([] { return false; }, 0.3);
    CHECK_EQ(changes, 0);
  } // and it can be let go of at any time
  NetworkWatch again([] {});
  again.Start();
}
