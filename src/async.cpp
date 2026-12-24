#include "async.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>

namespace som::async {
namespace {

std::mutex g_mutex;
std::deque<std::function<void()>> g_queue;
std::function<void()> g_waker;
uint64_t g_era = 0;

struct Timer {
  TimerId id;
  std::function<void()> fn;
};
std::multimap<double, Timer> g_timers; // UI thread only
TimerId g_nextTimer = 1;

} // namespace

double Now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

uint64_t Era() {
  std::lock_guard lock(g_mutex);
  return g_era;
}

void Post(std::function<void()> fn) { Post(std::move(fn), Era()); }

void Post(std::function<void()> fn, uint64_t era) {
  std::function<void()> waker;
  {
    std::lock_guard lock(g_mutex);
    if (era != g_era) return;
    g_queue.push_back(std::move(fn));
    if (g_queue.size() == 1) waker = g_waker;
  }
  if (waker) waker();
}

void SetWaker(std::function<void()> waker) {
  std::lock_guard lock(g_mutex);
  g_waker = std::move(waker);
}

TimerId After(double seconds, std::function<void()> fn) {
  const TimerId id = g_nextTimer++;
  g_timers.emplace(Now() + std::max(0.0, seconds), Timer{id, std::move(fn)});
  return id;
}

void CancelTimer(TimerId id) {
  std::erase_if(g_timers, [id](const auto& entry) { return entry.second.id == id; });
}

bool RunReady() {
  bool ran = false;
  for (;;) {
    std::function<void()> next;
    if (!g_timers.empty() && g_timers.begin()->first <= Now()) {
      next = std::move(g_timers.begin()->second.fn);
      g_timers.erase(g_timers.begin());
    } else {
      std::lock_guard lock(g_mutex);
      if (g_queue.empty()) return ran;
      next = std::move(g_queue.front());
      g_queue.pop_front();
    }
    ran = true;
    if (next) next();
  }
}

double SecondsUntilNextTimer() {
  return g_timers.empty() ? -1 : std::max(0.0, g_timers.begin()->first - Now());
}

void Reset() {
  // Dropping one may release something that queues or cancels another.
  std::deque<std::function<void()>> queue;
  {
    std::lock_guard lock(g_mutex);
    queue.swap(g_queue);
    ++g_era;
  }
  auto timers = std::exchange(g_timers, {});
}

CancelToken CancelToken::Make() {
  CancelToken token;
  token.state_ = std::make_shared<State>();
  return token;
}

void CancelToken::Cancel() const {
  if (!state_ || state_->cancelled) return;
  state_->cancelled = true;
  for (auto& handler : std::exchange(state_->handlers, {})) handler();
}

void CancelToken::OnCancel(std::function<void()> fn) const {
  if (!state_) return;
  if (state_->cancelled) fn();
  else state_->handlers.push_back(std::move(fn));
}

Task<void> Sleep(double seconds) {
  Promise<void> done;
  After(seconds, [done] { done.Resolve(); });
  return done.GetTask();
}

void InBackground(std::function<void()> fn) {
  auto* boxed = new std::function<void()>(std::move(fn));
  const auto run = [](PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<std::function<void()>> work(static_cast<std::function<void()>*>(context));
    (*work)();
  };
  if (!TrySubmitThreadpoolCallback(run, boxed, nullptr)) run(nullptr, boxed); // out of memory: at least it's done
}

Task<void> NextTurn() {
  Promise<void> done;
  Post([done] { done.Resolve(); });
  return done.GetTask();
}

} // namespace som::async
