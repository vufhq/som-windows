#pragma once
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include "audio_player.h"

namespace fake {

// Speakers that keep what they are given instead of sounding it, at any speed.
struct Heard {
  std::mutex mutex;
  std::vector<float> samples; // everything played, first channel only
  som::AudioFormat format;
  std::atomic<int> opened{0};
  std::atomic<bool> none{false};   // nothing is plugged in
  std::atomic<bool> pulled{false}; // unplugged just now
  double speed = 1;
  size_t Count() { std::lock_guard lock(mutex); return samples.size(); }
  std::vector<float> Last(size_t n) { std::lock_guard lock(mutex); return {samples.end() - (ptrdiff_t)std::min(n, samples.size()), samples.end()}; }
};

class Speakers : public som::AudioDevice {
  using Clock = std::chrono::steady_clock;
public:
  explicit Speakers(std::shared_ptr<Heard> heard) : heard_(std::move(heard)) {}
  bool Open(const som::AudioFormat& format) override {
    if (heard_->none) return false;
    heard_->pulled = false;
    ++heard_->opened;
    format_ = format;
    { std::lock_guard lock(heard_->mutex); heard_->format = format; }
    capacity_ = format.rate * 6 / 100;
    queued_ = 0;
    running_ = false;
    return true;
  }
  int Queued() override {
    if (heard_->pulled) return -1;
    if (running_) {
      const auto now = Clock::now();
      const double gone = std::chrono::duration<double>(now - since_).count() * heard_->speed * format_.rate;
      if (gone >= 1) { queued_ = std::max(0.0, queued_ - gone); since_ = now; }
    }
    return (int)queued_;
  }
  int Room() override { return std::max(0, capacity_ - std::max(0, Queued())); }
  void Write(const float* samples, int frames) override {
    Queued();
    queued_ += frames;
    std::lock_guard lock(heard_->mutex);
    for (int i = 0; i < frames; ++i) heard_->samples.push_back(samples[i * format_.channels]);
  }
  void Start() override { running_ = true; since_ = Clock::now(); }
  void Stop() override { Queued(); running_ = false; }
  void Clear() override { queued_ = 0; }
  void Wait() override { std::this_thread::sleep_for(std::chrono::milliseconds(2)); }

private:
  std::shared_ptr<Heard> heard_;
  som::AudioFormat format_;
  int capacity_ = 0;
  double queued_ = 0;
  bool running_ = false;
  Clock::time_point since_;
};

inline som::MakeAudioDevice MakeSpeakers(std::shared_ptr<Heard> heard) { return [heard] { return std::make_unique<Speakers>(heard); }; }

} // namespace fake
