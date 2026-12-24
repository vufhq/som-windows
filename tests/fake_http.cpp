#include "fake_http.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <cctype>
#include <chrono>

namespace fake {
namespace {

const char* Reason(int status) {
  switch (status) {
    case 200: return "OK"; case 206: return "Partial Content"; case 302: return "Found"; case 304: return "Not Modified";
    case 401: return "Unauthorized"; case 403: return "Forbidden"; case 404: return "Not Found"; case 416: return "Range Not Satisfiable";
    case 500: return "Internal Server Error"; default: return "Status";
  }
}

std::string Lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  return s;
}

} // namespace

std::string Decode(const std::string& text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) { out += (char)std::stoi(text.substr(i + 1, 2), nullptr, 16); i += 2; }
    else out += text[i];
  }
  return out;
}

bool HttpReply::Send(const std::string& bytes) {
  size_t at = 0;
  while (at < bytes.size() && !stopping_) {
    const int n = send(socket_, bytes.data() + at, (int)std::min<size_t>(bytes.size() - at, 1 << 20), 0);
    if (n <= 0) return false;
    at += n;
  }
  return !stopping_;
}

bool HttpReply::Head(int status, const std::vector<std::pair<std::string, std::string>>& headers, long long length) {
  std::string text = "HTTP/1.1 " + std::to_string(status) + " " + Reason(status) + "\r\n";
  for (const auto& [name, value] : headers) text += name + ": " + value + "\r\n";
  keepOpen_ = length >= 0;
  text += length >= 0 ? "Content-Length: " + std::to_string(length) + "\r\n\r\n" : "Connection: close\r\n\r\n";
  return Send(text);
}

bool HttpReply::Full(int status, const std::string& type, const std::string& body, std::vector<std::pair<std::string, std::string>> headers) {
  if (!type.empty()) headers.emplace_back("Content-Type", type);
  return Head(status, headers, (long long)body.size()) && Send(body);
}

void HttpReply::Wait(double seconds) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
  while (!stopping_ && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

void HttpReply::Drop() {
  keepOpen_ = false;
  const linger hard{1, 0}; // a reset, not a goodbye
  setsockopt(socket_, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&hard), sizeof hard);
}

HttpServer::HttpServer(Handler handler, int port, bool ipv6) : handler_(std::move(handler)), ipv6_(ipv6) {
  WSADATA data;
  WSAStartup(MAKEWORD(2, 2), &data);
  listener_ = socket(ipv6 ? AF_INET6 : AF_INET, SOCK_STREAM, 0);
  sockaddr_storage address{};
  int size;
  if (ipv6) {
    auto& a = reinterpret_cast<sockaddr_in6&>(address);
    a.sin6_family = AF_INET6;
    a.sin6_addr = in6addr_loopback;
    a.sin6_port = htons((u_short)port);
    size = sizeof a;
  } else {
    auto& a = reinterpret_cast<sockaddr_in&>(address);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((u_short)port);
    size = sizeof a;
  }
  if (bind(listener_, reinterpret_cast<sockaddr*>(&address), size) == 0 && listen(listener_, SOMAXCONN) == 0 &&
      getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &size) == 0)
    port_ = ntohs(ipv6 ? reinterpret_cast<sockaddr_in6&>(address).sin6_port : reinterpret_cast<sockaddr_in&>(address).sin_port);
  accept_ = std::thread([this] { Accept(); });
}

HttpServer::~HttpServer() { Stop(); }

void HttpServer::Stop() {
  if (stopping_.exchange(true)) return;
  closesocket(listener_);
  accept_.join();
  std::vector<std::thread> threads;
  {
    std::lock_guard lock(mutex_);
    for (uintptr_t s : sockets_) shutdown(s, SD_BOTH);
    threads.swap(threads_);
  }
  for (auto& t : threads) t.join();
}

std::string HttpServer::Url(const std::string& path) const {
  return std::string(ipv6_ ? "http://[::1]:" : "http://127.0.0.1:") + std::to_string(port_) + path;
}

std::vector<HttpRequest> HttpServer::Requests() const {
  std::lock_guard lock(mutex_);
  return requests_;
}

int HttpServer::Count(const std::string& path) const {
  std::lock_guard lock(mutex_);
  return (int)std::count_if(requests_.begin(), requests_.end(), [&](const HttpRequest& r) { return r.path == path; });
}

void HttpServer::Accept() {
  for (;;) {
    const SOCKET s = accept(listener_, nullptr, nullptr);
    if (s == INVALID_SOCKET) return;
    std::lock_guard lock(mutex_);
    if (stopping_) { closesocket(s); return; }
    sockets_.push_back(s);
    threads_.emplace_back([this, s] { Serve(s); });
  }
}

void HttpServer::Serve(uintptr_t s) {
  std::string buffer;
  const auto more = [&] {
    char chunk[16384];
    const int n = recv(s, chunk, sizeof chunk, 0);
    if (n <= 0) return false;
    if (buffer.empty() && chunk[0] == 0x16) return false; // someone starting TLS: hang up, as a plain server does
    buffer.append(chunk, n);
    return true;
  };
  for (bool open = true; open && !stopping_;) {
    size_t head;
    while ((head = buffer.find("\r\n\r\n")) == std::string::npos)
      if (!more()) { open = false; break; }
    if (!open) break;
    HttpRequest r;
    r.port = port_;
    size_t at = buffer.find("\r\n");
    const std::string first = buffer.substr(0, at);
    const size_t a = first.find(' '), b = first.rfind(' ');
    r.method = first.substr(0, a);
    r.target = first.substr(a + 1, b - a - 1);
    const size_t q = r.target.find('?');
    r.path = Decode(r.target.substr(0, q));
    for (size_t i = q; i != std::string::npos && i < r.target.size();) {
      const size_t next = r.target.find('&', i + 1);
      const std::string pair = r.target.substr(i + 1, next == std::string::npos ? next : next - i - 1);
      const size_t eq = pair.find('=');
      if (!pair.empty()) r.query[Decode(pair.substr(0, eq))] = eq == std::string::npos ? "" : Decode(pair.substr(eq + 1));
      i = next;
    }
    while (at < head) {
      const size_t end = buffer.find("\r\n", at + 2);
      const std::string line = buffer.substr(at + 2, end - at - 2);
      if (const size_t colon = line.find(':'); colon != std::string::npos) {
        const size_t value = line.find_first_not_of(' ', colon + 1);
        r.headers[Lower(line.substr(0, colon))] = value == std::string::npos ? "" : line.substr(value);
      }
      at = end;
    }
    const size_t length = r.Header("content-length").empty() ? 0 : std::stoul(r.Header("content-length"));
    while (buffer.size() < head + 4 + length)
      if (!more()) { open = false; break; }
    if (!open) break;
    r.body = buffer.substr(head + 4, length);
    buffer.erase(0, head + 4 + length);
    {
      std::lock_guard lock(mutex_);
      requests_.push_back(r);
    }
    HttpReply reply(s, stopping_);
    handler_(r, reply);
    open = reply.KeepOpen();
  }
  {
    std::lock_guard lock(mutex_);
    std::erase(sockets_, s);
  }
  closesocket(s);
}

} // namespace fake
