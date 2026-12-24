#include "song_stream.h"
#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <cstring>

namespace som {
namespace {

constexpr size_t kBlock = 64 * 1024;
// Downloaded ahead of the point being read: over six minutes of a 320 kbps MP3, or about 40 seconds of
// the largest studio-quality files.
constexpr uint64_t kAhead = 16 * 1024 * 1024;
// Kept behind it. A server that ignores ranges would have to start again from the beginning.
constexpr uint64_t kBehind = 4 * 1024 * 1024, kBehindUnranged = 64 * 1024 * 1024;
// A read this close past what has arrived waits for it instead of asking again from there.
constexpr uint64_t kNear = 512 * 1024;

std::optional<uint64_t> Number(std::string_view text) {
  while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
  while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
  if (text.empty() || text.size() > 18 || text.find_first_not_of("0123456789") != text.npos) return std::nullopt;
  return std::strtoull(std::string(text).c_str(), nullptr, 10);
}

} // namespace

struct SongStream::Sink : net::Sink {
  std::weak_ptr<SongStream> stream;
  int serial;
  Sink(std::weak_ptr<SongStream> s, int n) : stream(std::move(s)), serial(n) {}
  Flow OnHeaders(const net::Response& head) override { const auto s = stream.lock(); return s ? s->OnHeaders(serial, head) : Flow::Stop; }
  Flow OnData(const char* data, size_t size) override { const auto s = stream.lock(); return s ? s->OnData(serial, data, size) : Flow::Stop; }
  void OnDone(net::Error error) override { if (const auto s = stream.lock()) s->OnDone(serial, error); }
};

std::shared_ptr<SongStream> SongStream::Open(std::string url, net::Headers headers) {
  std::shared_ptr<SongStream> stream(new SongStream(std::move(url), std::move(headers)));
  Actions after;
  {
    std::lock_guard lock(stream->mutex_);
    stream->Connect(0, after);
  }
  for (const auto& act : after) act();
  return stream;
}

SongStream::~SongStream() { if (connected_ && request_) net::Cancel(request_); }

// --- Reading ----------------------------------------------------------------------------------------

void SongStream::ReadSoon(uint64_t at, char* out, size_t size, Done done) {
  Actions after;
  {
    std::lock_guard lock(mutex_);
    waiting_.push_back({at, out, size, std::move(done)});
    Serve(after);
  }
  for (const auto& act : after) act();
}

SongStream::Status SongStream::Read(uint64_t at, char* out, size_t size, size_t* got) {
  size_t total = 0;
  Status status = Status::Ok;
  while (total < size) {
    std::mutex m;
    std::condition_variable ready;
    bool answered = false;
    size_t n = 0;
    ReadSoon(at + total, out + total, size - total, [&](Status s, size_t count) {
      std::lock_guard lock(m);
      status = s;
      n = count;
      answered = true;
      ready.notify_one();
    });
    std::unique_lock lock(m);
    ready.wait(lock, [&] { return answered; });
    if (status != Status::Ok || n == 0) break;
    total += n;
  }
  if (got) *got = total;
  return status;
}

SongStream::Status SongStream::WaitUntilOpen() {
  std::mutex m;
  std::condition_variable ready;
  bool answered = false;
  {
    std::lock_guard lock(mutex_);
    if (closed_ || interrupted_) return Status::Interrupted;
    if (opened_) return Status::Ok;
    if (!connected_) return Status::Failed;
    opening_.push_back([&] { std::lock_guard inner(m); answered = true; ready.notify_one(); });
  }
  {
    std::unique_lock lock(m);
    ready.wait(lock, [&] { return answered; });
  }
  std::lock_guard lock(mutex_);
  return opened_ ? Status::Ok : closed_ || interrupted_ ? Status::Interrupted : Status::Failed;
}

bool SongStream::Peek(uint64_t at, char* out, size_t size) const {
  std::lock_guard lock(mutex_);
  if (at < begin_ || at + size > end_) return false;
  for (size_t done = 0; done < size;) {
    const uint64_t from = at + done - begin_;
    const std::string& block = blocks_[(size_t)(from / kBlock)];
    const size_t n = std::min(size - done, block.size() - (size_t)(from % kBlock));
    std::memcpy(out + done, block.data() + from % kBlock, n);
    done += n;
  }
  return true;
}

// Answers the reads that can be answered, and makes sure what the next one needs is on its way.
void SongStream::Serve(Actions& after) {
  for (size_t i = 0; i < waiting_.size();) {
    Waiting& w = waiting_[i];
    Status status = Status::Ok;
    size_t n = 0;
    if (closed_) status = Status::Interrupted;
    else if (w.at >= begin_ && w.at < end_) {
      n = (size_t)std::min<uint64_t>(w.size, end_ - w.at);
      for (size_t done = 0; done < n;) {
        const uint64_t from = w.at + done - begin_;
        const std::string& block = blocks_[(size_t)(from / kBlock)];
        const size_t part = std::min(n - done, block.size() - (size_t)(from % kBlock));
        std::memcpy(w.out + done, block.data() + from % kBlock, part);
        done += part;
      }
      readAt_ = w.at + n;
    } else if (w.size == 0 || (length_ && w.at >= *length_ && (whole_ || ranged_))) {
      n = 0; // the end
    } else if (interrupted_) {
      status = Status::Interrupted;
    } else {
      ++i;
      continue;
    }
    after.push_back([done = std::move(w.done), status, n] { done(status, n); });
    waiting_.erase(waiting_.begin() + i);
  }
  // Forget what is far behind, but nothing somebody is about to need.
  uint64_t keep = readAt_;
  for (const Waiting& w : waiting_) keep = std::min(keep, w.at);
  const uint64_t behind = ranged_ ? kBehind : kBehindUnranged;
  while (blocks_.size() > 1 && begin_ + kBlock + behind <= keep) { blocks_.pop_front(); begin_ += kBlock; }

  if (closed_) return;
  if (!waiting_.empty()) {
    const uint64_t at = waiting_.front().at;
    if (connected_) {
      // Still discarding what a server without ranges sends first, `end_` is where it will pick up.
      const bool coming = at >= begin_ && (at <= end_ + kNear || (opened_ && !ranged_));
      if (!coming) { Disconnect(after); Connect(at, after); }
    } else {
      Connect(at, after);
    }
  }
  if (connected_ && paused_ && (Ahead() < kAhead / 2 || !waiting_.empty())) {
    paused_ = false;
    after.push_back([id = request_] { net::Resume(id); });
  }
}

// --- The request ------------------------------------------------------------------------------------

void SongStream::Connect(uint64_t at, Actions& after) {
  if (at >= begin_ && at <= end_ + kNear && end_ > begin_) {
    at = end_; // carry on from what is here
  } else {
    if (opened_ && !ranged_) at -= std::min(at, kBehindUnranged); // it all comes past anyway
    blocks_.clear();
    begin_ = end_ = at;
  }
  connected_ = true;
  paused_ = gotData_ = false;
  request_ = 0;
  asked_ = at;
  skip_ = 0;
  const int serial = ++serial_;
  after.push_back([self = weak_from_this(), serial, at] {
    const auto s = self.lock();
    if (!s) return;
    net::Request request;
    request.url = s->url_;
    request.headers = s->headers_;
    request.headers.emplace_back("Range", "bytes=" + std::to_string(at) + "-");
    const net::Id id = net::Stream(net::Client::MusicStream, std::move(request), std::make_shared<Sink>(self, serial));
    bool stale;
    {
      std::lock_guard lock(s->mutex_);
      stale = s->serial_ != serial;
      if (!stale) s->request_ = id;
    }
    if (stale) net::Cancel(id);
  });
}

void SongStream::Disconnect(Actions& after) {
  if (!connected_) return;
  connected_ = false;
  ++serial_;
  if (request_) after.push_back([id = request_] { net::Cancel(id); });
  request_ = 0;
}

void SongStream::Fail(Status status, Actions& after) {
  if (status == Status::Failed) serverFailed_ = true;
  for (Waiting& w : waiting_) after.push_back([done = std::move(w.done), status] { done(status, 0); });
  waiting_.clear();
  for (auto& opened : opening_) after.push_back(std::move(opened));
  opening_.clear();
}

net::Sink::Flow SongStream::OnHeaders(int serial, const net::Response& head) {
  Actions after;
  auto flow = net::Sink::Flow::Continue;
  {
    std::lock_guard lock(mutex_);
    if (serial != serial_) return net::Sink::Flow::Stop;
    if (head.status == 416 && opened_) {
      // Nothing there: the file ends before it.
      connected_ = false;
      length_ = std::min(length_.value_or(asked_), asked_);
      whole_ = true;
      flow = net::Sink::Flow::Stop;
      Serve(after);
    } else if (head.status < 200 || head.status > 299) {
      connected_ = false;
      flow = net::Sink::Flow::Stop;
      Fail(Status::Failed, after);
    } else {
      const std::string range = head.Header("Content-Range"); // bytes 0-1/48213
      if (head.status == 206) {
        ranged_ = true;
        const size_t slash = range.rfind('/'), dash = range.find('-'), space = range.find(' ');
        if (slash != range.npos) if (const auto total = Number(std::string_view(range).substr(slash + 1))) length_ = total;
        if (space != range.npos && dash != range.npos && dash > space)
          if (const auto from = Number(std::string_view(range).substr(space + 1, dash - space - 1)); from && *from < asked_) skip_ = asked_ - *from;
      } else {
        ranged_ = false;
        skip_ = asked_;
        if (const auto total = Number(head.Header("Content-Length")); total && !whole_) length_ = total;
      }
      if (!opened_) {
        opened_ = true;
        type_ = head.Header("Content-Type");
        for (auto& opened : opening_) after.push_back(std::move(opened));
        opening_.clear();
      }
    }
  }
  for (const auto& act : after) act();
  return flow;
}

void SongStream::Append(const char* data, size_t size) {
  end_ += size;
  while (size > 0) {
    if (blocks_.empty() || blocks_.back().size() == kBlock) { blocks_.emplace_back(); blocks_.back().reserve(kBlock); }
    std::string& block = blocks_.back();
    const size_t n = std::min(size, kBlock - block.size());
    block.append(data, n);
    data += n;
    size -= n;
  }
}

net::Sink::Flow SongStream::OnData(int serial, const char* data, size_t size) {
  Actions after;
  auto flow = net::Sink::Flow::Continue;
  {
    std::lock_guard lock(mutex_);
    if (serial != serial_) return net::Sink::Flow::Stop;
    const size_t dropped = (size_t)std::min<uint64_t>(size, skip_);
    skip_ -= dropped;
    if (size > dropped) {
      Append(data + dropped, size - dropped);
      gotData_ = true;
      attempts_ = 0;
      serverFailed_ = false;
      Serve(after);
      if (serial != serial_) flow = net::Sink::Flow::Stop; // another part is wanted now
      else if (waiting_.empty() && Ahead() >= kAhead) { paused_ = true; flow = net::Sink::Flow::Pause; }
    }
  }
  for (const auto& act : after) act();
  return flow;
}

void SongStream::OnDone(int serial, net::Error error) {
  Actions after;
  {
    std::lock_guard lock(mutex_);
    if (serial != serial_ || !connected_) return;
    connected_ = false;
    request_ = 0;
    // A server converting a song guesses its length, and closes the connection when it runs out early.
    const bool complete = error == net::Error::None && (!length_ || end_ >= *length_ || !ranged_);
    const bool guessedLong = !ranged_ && opened_ && length_ && skip_ == 0 && end_ >= *length_ / 10 * 9;
    if (opened_ && (complete || guessedLong)) {
      length_ = end_;
      whole_ = true;
      Serve(after);
    } else if (!waiting_.empty() || !opened_) {
      // Somebody is waiting: once more from here, unless that is what just failed.
      if (opened_ && attempts_++ == 0) Connect(waiting_.front().at, after);
      else Fail(Status::Failed, after);
    } // else it is asked for again when it is needed
  }
  for (const auto& act : after) act();
}

// --- The rest ---------------------------------------------------------------------------------------

std::optional<uint64_t> SongStream::Length() const { std::lock_guard lock(mutex_); return length_; }
bool SongStream::Ranged() const { std::lock_guard lock(mutex_); return ranged_; }
std::string SongStream::Type() const { std::lock_guard lock(mutex_); return type_; }
std::pair<uint64_t, uint64_t> SongStream::Held() const { std::lock_guard lock(mutex_); return {begin_, end_}; }
bool SongStream::ServerFailed() const { std::lock_guard lock(mutex_); return serverFailed_; }

void SongStream::Interrupt() {
  Actions after;
  {
    std::lock_guard lock(mutex_);
    interrupted_ = true;
    // Somebody was kept waiting, so this connection may have gone quiet: the next read makes another.
    if (ranged_ && !waiting_.empty()) Disconnect(after);
    Fail(Status::Interrupted, after);
  }
  for (const auto& act : after) act();
}

void SongStream::Continue() {
  std::lock_guard lock(mutex_);
  interrupted_ = false;
  attempts_ = 0;
}

void SongStream::Close() {
  Actions after;
  {
    std::lock_guard lock(mutex_);
    closed_ = true;
    Disconnect(after);
    Fail(Status::Interrupted, after);
    blocks_.clear();
    begin_ = end_ = 0;
  }
  for (const auto& act : after) act();
}

} // namespace som
