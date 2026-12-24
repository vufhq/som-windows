#include "audio_player.h"
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include "async.h"

namespace som {
namespace {

constexpr double kDecodeAhead = 4;     // seconds of sound kept ready
constexpr double kEnoughToStart = 0.25; // before a song starts, or after a skip
constexpr double kEnoughToResume = 1.5; // after it ran dry, so it doesn't stutter
constexpr double kRamp = 0.015;        // seconds a change of volume takes, so it doesn't click

} // namespace

// One song: a thread that reads and decodes it, and the sound waiting to be heard.
class AudioPlayer::Item {
public:
  struct Supply {
    enum class Kind { Waiting, Sound, End, Failed } kind = Kind::Waiting;
    AudioFormat format;
    int serial = 0;      // goes up with each skip
    double seconds = 0;  // of sound ready
    bool last = false;   // nothing follows it
  };

  Item(std::string url, net::Headers headers, double start, std::function<void()> changed)
      : url_(std::move(url)), headers_(std::move(headers)), start_(start), changed_(std::move(changed)), thread_([this] { Run(); }) {}
  ~Item() { Close(); if (thread_.joinable()) thread_.join(); }

  void Close() {
    std::shared_ptr<SongStream> stream;
    {
      std::lock_guard lock(mutex_);
      closed_ = true;
      stream = stream_;
    }
    wake_.notify_all();
    if (stream) stream->Close();
  }
  bool Finished() const { std::lock_guard lock(mutex_); return finished_; }

  void Seek(double seconds) {
    std::shared_ptr<SongStream> stream;
    {
      std::lock_guard lock(mutex_);
      if (status_ == Status::Failed) return;
      seekTo_ = seconds;
      ++serial_;
      sound_.clear();
      taken_ = 0;
      ready_ = 0;
      over_ = broken_ = false;
      stream = stream_;
    }
    wake_.notify_all();
    if (stream) stream->Interrupt(); // it may be waiting for a part of the song nobody wants now
  }

  Supply Look() const {
    std::lock_guard lock(mutex_);
    Supply s;
    s.serial = serial_;
    s.seconds = ready_;
    s.last = over_ || broken_;
    if (!sound_.empty()) { s.kind = Supply::Kind::Sound; s.format = sound_.front().format; }
    else if (over_) s.kind = Supply::Kind::End;
    else if (broken_) s.kind = Supply::Kind::Failed;
    return s;
  }

  // Up to `frames` of one format. None when the listener has skipped meanwhile.
  int Take(float* out, int frames, int serial, double* time) {
    int n = 0;
    {
      std::lock_guard lock(mutex_);
      if (serial != serial_ || sound_.empty()) return 0;
      AudioChunk& chunk = sound_.front();
      n = std::min(frames, chunk.Frames() - taken_);
      const float* from = chunk.samples.data() + (size_t)taken_ * chunk.format.channels;
      std::copy(from, from + (size_t)n * chunk.format.channels, out);
      *time = chunk.time + (double)taken_ / chunk.format.rate;
      taken_ += n;
      ready_ -= (double)n / chunk.format.rate;
      if (taken_ >= chunk.Frames()) { sound_.pop_front(); taken_ = 0; }
      if (sound_.empty()) ready_ = 0;
    }
    wake_.notify_all();
    return n;
  }

  Status GetStatus() const { std::lock_guard lock(mutex_); return status_; }
  bool ServerFailed() const { std::lock_guard lock(mutex_); return serverFailed_; }
  double Duration() const { std::lock_guard lock(mutex_); return duration_; }
  int Serial() const { std::lock_guard lock(mutex_); return serial_; }
  // The sound that had arrived has been heard, and no more is coming.
  void GiveUp() { std::lock_guard lock(mutex_); if (broken_ && sound_.empty()) status_ = Status::Failed; }

private:
  void Run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Decode();
    CoUninitialize();
    std::lock_guard lock(mutex_);
    finished_ = true;
  }

  void Decode() {
    const auto stream = SongStream::Open(url_, headers_);
    {
      std::lock_guard lock(mutex_);
      if (closed_) return;
      stream_ = stream;
    }
    std::unique_ptr<AudioTrack> track;
    for (;;) { // a skip while it is still opening interrupts that
      track = AudioTrack::Open(stream);
      std::lock_guard lock(mutex_);
      if (closed_) break;
      if (!track && seekTo_) { stream->Continue(); continue; }
      if (track) { duration_ = track->Duration(); break; }
      status_ = Status::Failed;
      serverFailed_ = stream->ServerFailed();
      break;
    }
    if (!track) { stream->Close(); changed_(); return; }
    {
      std::lock_guard lock(mutex_);
      if (!seekTo_ && start_ > 0) seekTo_ = start_;
    }
    bool opened = false;
    AudioChunk chunk;
    for (;;) {
      std::optional<double> to;
      int serial;
      {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [&] { return closed_ || seekTo_ || (!over_ && !broken_ && (ready_ < kDecodeAhead || !opened)); });
        if (closed_) break;
        to = std::exchange(seekTo_, std::nullopt);
        serial = serial_;
        if (to) stream->Continue();
      }
      if (to) {
        if (!track->Seek(*to)) { Broken(serial, *stream); continue; }
        if (!opened) { opened = true; Ready(); }
        continue;
      }
      if (!opened) { opened = true; Ready(); }
      const auto got = track->Read(chunk);
      if (got == AudioTrack::Got::Failed) { Broken(serial, *stream); continue; }
      {
        std::lock_guard lock(mutex_);
        if (serial != serial_) continue;
        if (got == AudioTrack::Got::End) over_ = true;
        else {
          ready_ += chunk.Seconds();
          sound_.push_back(std::move(chunk));
          chunk = {};
        }
      }
      changed_();
    }
    track.reset();
    stream->Close();
  }

  void Ready() {
    {
      std::lock_guard lock(mutex_);
      if (status_ == Status::Opening) status_ = Status::Ready;
    }
    changed_();
  }

  // No more can be read. What there is still plays, unless it was only interrupted by a skip.
  void Broken(int serial, const SongStream& stream) {
    {
      std::lock_guard lock(mutex_);
      if (serial != serial_ || seekTo_ || closed_) return;
      broken_ = true;
      serverFailed_ = stream.ServerFailed();
      if (status_ == Status::Opening) status_ = Status::Failed;
    }
    changed_();
  }

  const std::string url_;
  const net::Headers headers_;
  const double start_;
  const std::function<void()> changed_; // from the decoding thread
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::shared_ptr<SongStream> stream_;
  std::deque<AudioChunk> sound_;
  int taken_ = 0; // frames of the first chunk already given out
  double ready_ = 0;
  std::optional<double> seekTo_;
  int serial_ = 0;
  bool over_ = false, broken_ = false, closed_ = false, finished_ = false, serverFailed_ = false;
  Status status_ = Status::Opening;
  double duration_ = 0;
  std::thread thread_; // last, so everything it uses is there
};

// What the UI thread and the output thread share.
struct AudioPlayer::Core : std::enable_shared_from_this<AudioPlayer::Core> {
  using Clock = std::chrono::steady_clock;

  std::mutex mutex;
  std::condition_variable wake;
  MakeAudioDevice make;
  AudioPlayer* owner = nullptr; // UI thread only
  bool told = false;            // onChange is on its way

  std::shared_ptr<Item> item;
  bool playing = false; // meant to
  float gain = 0.8f;
  bool quit = false;
  bool sounding = false, ended = false, noDevice = false;
  double heard = 0; // the song's time at `measured`
  Clock::time_point measured = Clock::now();
  std::thread thread;

  // With `mutex` held.
  void Tell() {
    if (std::exchange(told, true)) return;
    async::Post([weak = weak_from_this()] {
      const auto core = weak.lock();
      if (!core) return;
      { std::lock_guard lock(core->mutex); core->told = false; }
      if (core->owner && core->owner->onChange) core->owner->onChange();
    });
  }
  void SetSounding(bool on) {
    if (sounding == on) return;
    sounding = on;
    Tell();
  }
  double Now() const { return heard + (sounding ? std::chrono::duration<double>(Clock::now() - measured).count() : 0); }

  void Run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
      const auto device = make();
      Play(*device);
    }
    CoUninitialize();
  }

  void Play(AudioDevice& device) {
    std::shared_ptr<Item> current;
    AudioFormat format;             // what the device is open for
    int serial = -1;
    bool running = false;
    double needed = kEnoughToStart, written = 0; // written: the song's time at the end of what the device was given
    float level = 0;
    std::vector<float> buffer;

    std::unique_lock lock(mutex);
    const auto stop = [&] {
      if (running) device.Stop();
      running = false;
      SetSounding(false);
    };
    // Lets go of the lock while the device or the song is waited for.
    const auto rest = [&] { lock.unlock(); device.Wait(); lock.lock(); };

    while (!quit) {
      const auto supply = item ? item->Look() : Item::Supply{};
      const bool moved = item != current || supply.serial != serial;
      int queued = format.rate ? device.Queued() : 0;
      if (queued < 0) { // unplugged: whatever is the default now
        stop();
        format = {};
        queued = 0;
      }
      if (sounding && !moved) { heard = written - (double)queued / format.rate; measured = Clock::now(); }
      if (moved) {
        stop();
        if (format.rate) device.Clear();
        current = item;
        serial = supply.serial;
        needed = kEnoughToStart;
        level = 0;
        queued = 0;
      }
      if (!item || !playing) {
        stop();
        wake.wait(lock);
        continue;
      }
      const bool enough = supply.kind == Item::Supply::Kind::Sound && (running || supply.last || supply.seconds >= needed);
      if (!enough) {
        if (running && queued > 0) { rest(); continue; } // let it play out
        if (supply.kind == Item::Supply::Kind::End) {
          stop();
          playing = false;
          ended = true;
          Tell();
          continue;
        }
        if (supply.kind == Item::Supply::Kind::Failed) { stop(); item->GiveUp(); Tell(); }
        else if (running) { stop(); needed = kEnoughToResume; }
        wake.wait(lock);
        continue;
      }
      if (supply.format != format) {
        if (running && queued > 0) { rest(); continue; }
        stop();
        lock.unlock();
        const bool open = device.Open(supply.format);
        lock.lock();
        format = open ? supply.format : AudioFormat{};
        if (!open) { noDevice = true; playing = false; Tell(); }
        continue;
      }
      const int room = std::min(device.Room(), 4096);
      if (room > 0) {
        buffer.resize((size_t)room * format.channels);
        double time = 0;
        const int frames = item->Take(buffer.data(), room, serial, &time);
        if (frames == 0) continue;
        const float step = (float)(1 / (kRamp * format.rate));
        float* p = buffer.data();
        for (int i = 0; i < frames; ++i) {
          level += std::clamp(gain - level, -step, step);
          for (int c = 0; c < format.channels; ++c) *p++ *= level;
        }
        device.Write(buffer.data(), frames);
        written = time + (double)frames / format.rate;
        if (!running) {
          device.Start();
          running = true;
          heard = time;
          measured = Clock::now();
          SetSounding(true);
        }
        continue; // there may be room for more
      }
      if (!running) { device.Start(); running = true; heard = written - (double)queued / format.rate; measured = Clock::now(); SetSounding(true); }
      rest();
    }
    stop();
  }
};

AudioPlayer::AudioPlayer(MakeAudioDevice device) : core_(std::make_shared<Core>()) {
  core_->make = std::move(device);
  core_->owner = this;
  core_->thread = std::thread([core = core_.get()] { core->Run(); });
}

AudioPlayer::~AudioPlayer() {
  Clear();
  core_->owner = nullptr;
  {
    std::lock_guard lock(core_->mutex);
    core_->quit = true;
  }
  core_->wake.notify_all();
  core_->thread.join();
}

void AudioPlayer::Load(const std::string& url, net::Headers headers, double start) {
  Clear();
  std::lock_guard lock(core_->mutex);
  core_->heard = start;
  core_->measured = Core::Clock::now();
  core_->item = std::make_shared<Item>(url, std::move(headers), start, [weak = std::weak_ptr<Core>(core_)] {
    const auto core = weak.lock();
    if (!core) return;
    { std::lock_guard inner(core->mutex); core->Tell(); }
    core->wake.notify_all();
  });
}

void AudioPlayer::Clear() {
  std::shared_ptr<Item> old;
  {
    std::lock_guard lock(core_->mutex);
    old = std::exchange(core_->item, nullptr);
    core_->playing = core_->ended = core_->noDevice = false;
    core_->SetSounding(false);
    core_->heard = 0;
  }
  core_->wake.notify_all();
  if (old) { old->Close(); retired_.push_back(std::move(old)); }
  std::erase_if(retired_, [](const auto& item) { return item->Finished(); });
}

void AudioPlayer::Play() {
  {
    std::lock_guard lock(core_->mutex);
    core_->playing = core_->item != nullptr;
    core_->noDevice = false;
  }
  core_->wake.notify_all();
}

void AudioPlayer::Pause() {
  {
    std::lock_guard lock(core_->mutex);
    core_->heard = core_->Now();
    core_->playing = false;
    core_->measured = Core::Clock::now();
    core_->SetSounding(false);
  }
  core_->wake.notify_all();
}

void AudioPlayer::Seek(double seconds) {
  {
    std::lock_guard lock(core_->mutex);
    if (!core_->item) return;
    core_->item->Seek(seconds);
    core_->ended = false;
    core_->heard = seconds;
    core_->measured = Core::Clock::now();
    core_->SetSounding(false);
  }
  core_->wake.notify_all();
}

void AudioPlayer::SetGain(float gain) { std::lock_guard lock(core_->mutex); core_->gain = std::clamp(gain, 0.0f, 1.0f); }

AudioPlayer::Status AudioPlayer::GetStatus() const { std::lock_guard lock(core_->mutex); return core_->item ? core_->item->GetStatus() : Status::None; }
bool AudioPlayer::ServerFailed() const { std::lock_guard lock(core_->mutex); return core_->item && core_->item->ServerFailed(); }
bool AudioPlayer::Ended() const { std::lock_guard lock(core_->mutex); return core_->ended; }
bool AudioPlayer::NoDevice() const { std::lock_guard lock(core_->mutex); return core_->noDevice; }
double AudioPlayer::Time() const { std::lock_guard lock(core_->mutex); return core_->Now(); }
double AudioPlayer::Duration() const { std::lock_guard lock(core_->mutex); return core_->item ? core_->item->Duration() : 0; }

AudioPlayer::Control AudioPlayer::GetControl() const {
  std::lock_guard lock(core_->mutex);
  return !core_->playing ? Control::Paused : core_->sounding ? Control::Playing : Control::Waiting;
}

} // namespace som
