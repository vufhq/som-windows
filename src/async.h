#pragma once
#include <coroutine>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// The UI thread's queue, and coroutines that run on it.
//
// som's services are written the way their Swift counterparts are: `co_await` a network call and
// carry on, always on the UI thread. A Task starts at once and runs until it first has to wait, as
// awaiting an async function does in Swift; whoever awaits it carries on through the queue. Nothing
// here is safe to touch from another thread except Post().
//
// A coroutine's parameters must be taken by value: a reference may be gone by the time it resumes.
namespace som::async {

// Runs `fn` on the UI thread, in order. Safe from any thread.
void Post(std::function<void()> fn);
// The same for an answer to something asked in `era`: it is dropped if Reset() has been called since.
uint64_t Era();
void Post(std::function<void()> fn, uint64_t era);
// Called, from whichever thread posted, when there is something for the UI thread to do.
void SetWaker(std::function<void()> waker);

using TimerId = uint64_t;
TimerId After(double seconds, std::function<void()> fn);
void CancelTimer(TimerId id);

// Runs everything that is due, and whatever that queues. False when there was nothing to do.
bool RunReady();
// Until the next timer; negative when there is none.
double SecondsUntilNextTimer();
// Drops everything queued without running it, and answers from the network and the background that are still to
// come. For the tests, where one app follows another: whoever waited for them has gone.
void Reset();
// Seconds on a clock that only goes forward.
double Now();

// Asks a piece of work to stop. Copies share one state.
class CancelToken {
public:
  CancelToken() = default; // never cancelled
  static CancelToken Make();
  bool Cancelled() const { return state_ && state_->cancelled; }
  void Cancel() const;
  // Runs `fn` when cancelled, or right away if it already was.
  void OnCancel(std::function<void()> fn) const;
  explicit operator bool() const { return state_ != nullptr; }

private:
  struct State { bool cancelled = false; std::vector<std::function<void()>> handlers; };
  std::shared_ptr<State> state_;
};

namespace detail {

using Unit = std::monostate;
template <class T> using Stored = std::conditional_t<std::is_void_v<T>, Unit, T>;

template <class T> struct State {
  std::optional<Stored<T>> value;
  std::vector<std::coroutine_handle<>> waiters;

  void Complete(Stored<T> v) {
    if (value) return;
    value.emplace(std::move(v));
    for (auto handle : std::exchange(waiters, {})) Post([handle] { handle.resume(); });
  }
};

template <class T> struct Awaiter {
  std::shared_ptr<State<T>> state;
  bool await_ready() const { return state->value.has_value(); }
  void await_suspend(std::coroutine_handle<> handle) const { state->waiters.push_back(handle); }
  T await_resume() const {
    if constexpr (!std::is_void_v<T>) {
      // The last one to look may keep it; anyone else gets a copy.
      if (state.use_count() == 1) return std::move(*state->value);
      return *state->value;
    }
  }
};

template <class T> struct PromiseBase {
  std::shared_ptr<State<T>> state = std::make_shared<State<T>>();
  std::suspend_never initial_suspend() noexcept { return {}; }
  std::suspend_never final_suspend() noexcept { return {}; }
  void unhandled_exception() { std::terminate(); }
};

} // namespace detail

// The eventual result of a coroutine, or of a Promise. Copies share it, and any number may await it.
template <class T = void> class Task {
public:
  struct promise_type : detail::PromiseBase<T> {
    Task get_return_object() { return Task(this->state); }
    template <class U> void return_value(U&& v) { this->state->Complete(std::forward<U>(v)); }
  };

  Task() = default;
  explicit Task(std::shared_ptr<detail::State<T>> state) : state_(std::move(state)) {}
  static Task Of(T value) {
    auto state = std::make_shared<detail::State<T>>();
    state->Complete(std::move(value));
    return Task(std::move(state));
  }

  explicit operator bool() const { return state_ != nullptr; }
  bool Done() const { return state_ && state_->value; }
  const T& Value() const { return *state_->value; }
  bool operator==(const Task& other) const { return state_ == other.state_; }

  detail::Awaiter<T> operator co_await() const& { return {state_}; }
  detail::Awaiter<T> operator co_await() && { return {std::move(state_)}; }

private:
  std::shared_ptr<detail::State<T>> state_;
};

template <> class Task<void> {
public:
  struct promise_type : detail::PromiseBase<void> {
    Task get_return_object() { return Task(this->state); }
    void return_void() { this->state->Complete(detail::Unit{}); }
  };

  Task() = default;
  explicit Task(std::shared_ptr<detail::State<void>> state) : state_(std::move(state)) {}

  explicit operator bool() const { return state_ != nullptr; }
  bool Done() const { return state_ && state_->value; }
  bool operator==(const Task& other) const { return state_ == other.state_; }

  detail::Awaiter<void> operator co_await() const& { return {state_}; }
  detail::Awaiter<void> operator co_await() && { return {std::move(state_)}; }

private:
  std::shared_ptr<detail::State<void>> state_;
};

// A Task finished by hand. Only the first Resolve counts.
template <class T = void> class Promise {
public:
  Task<T> GetTask() const { return Task<T>(state_); }
  bool Resolved() const { return state_->value.has_value(); }
  void Resolve(detail::Stored<T> v = detail::Stored<T>()) const { state_->Complete(std::move(v)); }

private:
  std::shared_ptr<detail::State<T>> state_ = std::make_shared<detail::State<T>>();
};

Task<void> Sleep(double seconds);
// Lets everything already queued go first.
Task<void> NextTurn();

// Runs `fn` on one of Windows' own background threads, for work that would hold up the interface.
void InBackground(std::function<void()> fn);
// The same, with what it returned.
template <class F> auto OnWorker(F fn) -> Task<std::invoke_result_t<F&>> {
  using T = std::invoke_result_t<F&>;
  Promise<T> done;
  InBackground([fn = std::make_shared<F>(std::move(fn)), done, era = Era()] {
    if constexpr (std::is_void_v<T>) {
      (*fn)();
      Post([done] { done.Resolve(); }, era);
    } else {
      // Boxed, since a queued function has to be copyable.
      auto value = std::make_shared<T>((*fn)());
      Post([done, value] { done.Resolve(std::move(*value)); }, era);
    }
  });
  return done.GetTask();
}

// Starts `fn`, a function returning a Task, on the queue's next turn: Swift's `Task { … }`. The
// function object is kept alive until it is done, so a lambda may capture what it needs.
template <class F> auto Spawn(F fn) -> std::invoke_result_t<F&> {
  co_await NextTurn();
  co_return co_await fn();
}

} // namespace som::async

namespace som {

using async::CancelToken;
using async::Task;

// A value, or why there is none. Stands in for Swift's `throws`.
template <class T, class E> class Result {
public:
  Result(T value) : data_(std::in_place_index<0>, std::move(value)) {}
  Result(E error) : data_(std::in_place_index<1>, std::move(error)) {}
  bool Ok() const { return data_.index() == 0; }
  explicit operator bool() const { return Ok(); }
  const T& Value() const { return std::get<0>(data_); }
  T& Value() { return std::get<0>(data_); }
  const E& Error() const { return std::get<1>(data_); }

private:
  std::variant<T, E> data_;
};

template <class E> class Result<void, E> {
public:
  Result() = default;
  Result(E error) : error_(std::move(error)) {}
  bool Ok() const { return !error_; }
  explicit operator bool() const { return Ok(); }
  const E& Error() const { return *error_; }

private:
  std::optional<E> error_;
};

} // namespace som
