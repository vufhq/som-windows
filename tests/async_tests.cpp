#include "test.h"
#include <atomic>
#include <memory>
#include <windows.h>

using namespace som;
using async::Promise;

static Task<int> AddLater(Promise<int> a, int b) { co_return co_await a.GetTask() + b; }

TEST(async, RunsUntilItHasToWaitThenCarriesOnThroughTheQueue) {
  std::vector<int> order;
  Promise<int> p;
  const auto work = [&]() -> Task<void> { order.push_back(1); co_await p.GetTask(); order.push_back(3); };
  const Task<void> t = work();
  order.push_back(2);
  p.Resolve(5);
  CHECK(!t.Done()); // not inside Resolve
  test::Settle();
  CHECK(t.Done());
  CHECK((order == std::vector<int>{1, 2, 3}));
}

TEST(async, SeveralCanAwaitOneAnswer) {
  Promise<int> p;
  const Task<int> a = AddLater(p, 1), b = AddLater(p, 2);
  p.Resolve(10);
  p.Resolve(99); // only the first counts
  CHECK_EQ(test::Wait(a), 11);
  CHECK_EQ(test::Wait(b), 12);
}

TEST(async, SpawnKeepsWhatItCapturedAlive) {
  Promise<void> gate;
  int seen = 0;
  Task<int> t;
  {
    auto value = std::make_shared<int>(41);
    t = async::Spawn([value, gate, &seen]() -> Task<int> { co_await gate.GetTask(); seen = *value; co_return *value + 1; });
  }
  test::Settle();
  CHECK_EQ(seen, 0);
  gate.Resolve();
  CHECK_EQ(test::Wait(t), 42);
}

TEST(async, TimersRunInOrderAndCanBeCancelled) {
  std::vector<int> order;
  async::After(0.03, [&] { order.push_back(2); });
  async::After(0.01, [&] { order.push_back(1); });
  const auto id = async::After(0.02, [&] { order.push_back(9); });
  async::CancelTimer(id);
  CHECK(async::SecondsUntilNextTimer() <= 0.01);
  CHECK(test::Until([&] { return order.size() == 2; }));
  CHECK((order == std::vector<int>{1, 2}));
  CHECK(async::SecondsUntilNextTimer() < 0);
}

TEST(async, AResetAlsoDropsAnswersStillOnTheirWay) {
  std::atomic<bool> go{false}, gone{false};
  bool answered = false;
  async::Spawn([&]() -> Task<void> {
    co_await async::OnWorker([&] { while (!go) ::Sleep(1); gone = true; });
    answered = true;
  });
  async::RunReady();
  async::Reset(); // as if whoever asked had gone
  go = true;
  while (!gone) ::Sleep(1);
  test::Until([] { return false; }, 0.05);
  CHECK(!answered);
  CHECK(test::Wait(async::OnWorker([] { return true; }))); // and what is asked from now on is answered
}

TEST(async, CancelReachesLateListenersToo) {
  const CancelToken token = CancelToken::Make();
  int calls = 0;
  token.OnCancel([&] { ++calls; });
  token.Cancel();
  token.Cancel();
  token.OnCancel([&] { ++calls; });
  CHECK_EQ(calls, 2);
  CHECK(token.Cancelled());
  CHECK(!CancelToken().Cancelled());
}
