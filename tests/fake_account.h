#pragma once
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "fake_http.h"
#include "json.h"

// som's account service on this PC, as far as the app uses it: signing in and out, invite codes, and
// playlists with row-level security. For tests and som_fake_server; nothing in it is a real account.
namespace fake {

class AccountServer {
public:
  explicit AccountServer(int port = 0);
  std::string Url() const { return http_->Url(); }
  int Port() const { return http_->Port(); }
  std::vector<HttpRequest> Requests() const { return http_->Requests(); }
  int Count(const std::string& path) const { return http_->Count(path); }
  void Stop() { http_->Stop(); }

  // Any email signs in, with any password but this one.
  static constexpr const char* kWrongPassword = "wrong-password";
  static constexpr const char* kInvite = "SMTRY222";
  static std::string UserId(const std::string& email);

  // What the server holds for this listener, and putting something there as another device would.
  std::vector<std::string> PlaylistNames(const std::string& email) const;
  void AddPlaylist(const std::string& email, const std::string& id, const std::string& name);

  std::atomic<bool> endSessions{false}; // refuses every token, as after a password change
  std::atomic<int> tokenSeconds{3600};
  std::atomic<double> delay{0};         // before each answer

private:
  using Value = som::json::Value;
  void Handle(const HttpRequest& request, HttpReply& reply);
  void Rest(const HttpRequest& request, HttpReply& reply, const std::string& user);
  std::string Now();
  mutable std::mutex mutex_;
  std::map<std::string, std::string> emails_;   // by user ID
  std::vector<std::pair<std::string, Value>> playlists_, tracks_; // the owner, and the row
  int serial_ = 0;
  std::unique_ptr<HttpServer> http_;
};

} // namespace fake
