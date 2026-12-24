#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// A tiny HTTP/1.1 server on this PC, for tests and the fake music server. Every connection gets a
// thread, so one that stalls on purpose holds nothing else up.
namespace fake {

struct HttpRequest {
  std::string method, target, path;           // target is the path with its query, as sent
  std::map<std::string, std::string> query;   // decoded
  std::map<std::string, std::string> headers; // names in lower case
  std::string body;
  int port = 0;
  std::string Header(const std::string& name) const { const auto it = headers.find(name); return it == headers.end() ? "" : it->second; }
};

// One answer being written. Send() returns false once the other side has gone.
class HttpReply {
public:
  explicit HttpReply(uintptr_t socket, const std::atomic<bool>& stopping) : socket_(socket), stopping_(stopping) {}
  bool Send(const std::string& bytes);
  // Status line and headers. Without a length the connection closes at the end instead.
  bool Head(int status, const std::vector<std::pair<std::string, std::string>>& headers, long long length = -1);
  bool Full(int status, const std::string& type, const std::string& body, std::vector<std::pair<std::string, std::string>> headers = {});
  void Wait(double seconds); // returns early when the server is stopping
  bool KeepOpen() const { return keepOpen_; }
  void End() { keepOpen_ = false; } // closes the connection politely, however much was promised
  void Drop(); // cuts the connection, as a server that dies would: what was sent just before may be lost too
  void Finish() { keepOpen_ = false; } // closes it once all that was sent has arrived, even if more was promised

private:
  uintptr_t socket_;
  const std::atomic<bool>& stopping_;
  bool keepOpen_ = false;
};

class HttpServer {
public:
  using Handler = std::function<void(const HttpRequest&, HttpReply&)>;
  explicit HttpServer(Handler handler, int port = 0, bool ipv6 = false); // port 0 picks a free one
  ~HttpServer();
  int Port() const { return port_; }
  std::string Url(const std::string& path = "") const;
  std::vector<HttpRequest> Requests() const;
  int Count(const std::string& path) const;
  void Stop(); // and refuse connections from here on

private:
  void Accept();
  void Serve(uintptr_t socket);
  Handler handler_;
  uintptr_t listener_;
  int port_ = 0;
  bool ipv6_;
  std::atomic<bool> stopping_{false};
  std::thread accept_;
  mutable std::mutex mutex_;
  std::vector<std::thread> threads_;
  std::vector<uintptr_t> sockets_;
  std::vector<HttpRequest> requests_;
};

std::string Decode(const std::string& text); // percent-encoding

} // namespace fake
