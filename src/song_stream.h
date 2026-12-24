#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "net.h"

namespace som {

// A song's file on the listener's server, read in pieces as if it were a local one: the counterpart of
// HeaderStreamLoader. Bytes come over HTTP range requests, with whatever headers the address needs. A
// part of the file around the point being read is kept in memory, never on disk; downloading pauses when
// enough is waiting and carries on as it is read.
//
// A server that ignores ranges (Navidrome does, while it converts a song) sends the file from the start
// each time, so what isn't wanted is thrown away. Any thread may call any of this.
class SongStream : public std::enable_shared_from_this<SongStream> {
public:
  enum class Status {
    Ok,          // with no bytes: the end of the file
    Interrupted, // by Interrupt() or Close()
    Failed,      // the server refused, or stopped answering
  };
  using Done = std::function<void(Status, size_t)>;

  static std::shared_ptr<SongStream> Open(std::string url, net::Headers headers);
  ~SongStream();

  // At least one byte into `out`, which has to stay until `done` has run, on any thread.
  void ReadSoon(uint64_t at, char* out, size_t size, Done done);
  // Waits for all of it, short only at the end of the file.
  Status Read(uint64_t at, char* out, size_t size, size_t* got);
  Status WaitUntilOpen(); // until the server has answered, so that what follows is known

  // The whole file's length. A server converting a song only guesses it.
  std::optional<uint64_t> Length() const;
  bool Ranged() const; // the server sends any part asked for
  std::string Type() const; // audio/flac …
  // The first and one past the last byte in memory now.
  std::pair<uint64_t, uint64_t> Held() const;
  bool Peek(uint64_t at, char* out, size_t size) const; // only if it is all here already
  bool ServerFailed() const; // the last read that failed did so because of the server

  // Fails every read still waiting for the server, and any other that would have to wait, until
  // Continue(): the listener has skipped to another part of the song.
  void Interrupt();
  void Continue();
  void Close();

private:
  struct Waiting { uint64_t at; char* out; size_t size; Done done; };
  struct Sink;
  using Actions = std::vector<std::function<void()>>; // what to do once unlocked

  SongStream(std::string url, net::Headers headers) : url_(std::move(url)), headers_(std::move(headers)) {}
  void Serve(Actions& after);
  void Connect(uint64_t at, Actions& after);
  void Disconnect(Actions& after);
  void Fail(Status status, Actions& after);
  void Append(const char* data, size_t size);
  uint64_t Ahead() const { return end_ > readAt_ ? end_ - readAt_ : 0; }

  net::Sink::Flow OnHeaders(int serial, const net::Response& head);
  net::Sink::Flow OnData(int serial, const char* data, size_t size);
  void OnDone(int serial, net::Error error);

  const std::string url_;
  const net::Headers headers_;
  mutable std::mutex mutex_;
  std::deque<std::string> blocks_; // each kBlock long but the last
  uint64_t begin_ = 0, end_ = 0;   // what blocks_ covers
  uint64_t readAt_ = 0;            // where the last read ended
  std::vector<Waiting> waiting_;
  std::vector<std::function<void()>> opening_; // waiting for the first answer

  // The request under way. Callbacks of an older one carry an older serial.
  net::Id request_ = 0;
  int serial_ = 0;
  bool connected_ = false, paused_ = false, gotData_ = false;
  uint64_t asked_ = 0; // the offset it asked for
  uint64_t skip_ = 0;  // bytes still to throw away

  bool opened_ = false, ranged_ = false, whole_ = false; // whole_: the end is known for certain
  std::optional<uint64_t> length_;
  std::string type_;
  int attempts_ = 0;
  bool interrupted_ = false, closed_ = false, serverFailed_ = false;
};

} // namespace som
