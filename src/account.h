#pragma once
#include <functional>
#include <optional>
#include <string>
#include "async.h"
#include "net.h"

namespace som {

// Where som's accounts live: a Supabase project and its publishable key, which the build takes from the
// uncommitted config/supabase.conf.
struct SupabaseConfig {
  std::string url, publishableKey;

  // Only a project ref (20 lowercase letters and digits) and a publishable key are accepted. A secret or
  // legacy service-role key bypasses row-level security, so it must never reach an app.
  static std::optional<SupabaseConfig> Make(std::string_view project, std::string_view key);
  static std::optional<SupabaseConfig> FromBuild();
  bool operator==(const SupabaseConfig&) const = default;
};

struct AuthUser {
  std::string id, email;
  std::string Initial() const; // the letter on the account button
  bool operator==(const AuthUser&) const = default;
};

// What stays among the secrets between launches, so signing in once is enough.
struct AuthSession {
  std::string accessToken, refreshToken;
  double expiresAt = 0; // seconds since 1970
  AuthUser user;
  std::string Write() const; // the Mac's format
  static std::optional<AuthSession> Read(std::string_view json);
};

// Invite codes are eight characters from an alphabet without I and O. People paste them with spaces,
// dashes or in lowercase, so those are forgiven.
std::optional<std::string> NormalizeInviteCode(std::string_view raw);

struct AccountError {
  enum class Kind {
    NotConfigured,
    InvalidEmail,
    InvalidCredentials,
    EmailNotConfirmed,
    WeakPassword,
    InvalidInvite,
    EmailExists,
    RateLimited,
    Offline,
    SessionEnded, // the saved session is no longer accepted; the listener has to sign in again
    Server,
  };
  Kind kind = Kind::Server;
  std::string text; // for WeakPassword, InvalidInvite and Server
  std::string Message() const;
  bool operator==(const AccountError&) const = default;
};

// The listener's som account: Supabase Auth with email and password, spoken to over plain HTTPS.
//
// The session (including its refresh token) is kept encrypted on this PC. At launch a saved session signs
// the listener straight in, even offline; the access token is refreshed quietly when it is about to
// expire, and only a refresh token the server refuses signs them out.
class Account {
public:
  enum class State { Unconfigured, SignedOut, SignedIn };
  using Kind = AccountError::Kind;
  template <class T> using Answer = Task<Result<T, AccountError>>;
  using Request = std::function<Task<net::Response>(net::Request)>;

  // Where the session and the last email are kept.
  struct Storage {
    std::function<std::optional<std::string>()> loadSession;
    std::function<void(std::optional<std::string>)> saveSession;
    std::function<std::string()> loadEmail;
    std::function<void(const std::string&)> saveEmail;
    static Storage Memory();
  };

  Account(std::optional<SupabaseConfig> config, Storage storage, Request request = {}, std::function<double()> now = {});
  Account(const Account&) = delete;

  State GetState() const { return state_; }
  const AuthUser* User() const { return state_ == State::SignedIn ? &session_->user : nullptr; }
  const std::string& Notice() const { return notice_; } // why the listener was signed out without asking
  const std::string& RememberedEmail() const { return rememberedEmail_; }
  const std::optional<SupabaseConfig>& Config() const { return config_; }
  // After every sign-in and sign-out, so the app can open or close the account's data.
  std::function<void()> onChange;

  static constexpr double kRefreshMargin = 60; // refresh this long before the access token expires

  Answer<void> SignIn(std::string email, std::string password);
  // Creates the account through the `signup` function, which checks the invite code, then signs in.
  Answer<void> SignUp(std::string email, std::string password, std::string inviteCode);
  // Forgets the session on this PC and, when possible, ends it on the server too.
  Task<void> SignOut();
  // At launch: if the saved access token is stale, refresh it now rather than on first use.
  Task<void> Resume();
  // A current access token, refreshed first when it is close to expiring.
  Answer<std::string> AccessToken();
  // Sends a request to the project as the listener. A 401 (an access token the server no longer accepts)
  // is answered once by refreshing and trying again.
  Answer<net::Response> Authorized(net::Request request);

  static std::optional<AuthSession> ParseSession(const std::string& body, double now);
  static AccountError AuthError(int status, const std::string& body, bool refreshing);
  static std::string NormalizeEmail(std::string_view email);
  static bool IsPlausible(const std::string& email);

private:
  Answer<AuthSession> Refresh();
  Answer<AuthSession> Token(std::string grant, std::string body);
  Answer<net::Response> Perform(net::Request request);
  net::Request Post(const std::string& path, std::string body = {}) const;
  void Adopt(const AuthSession& fresh);
  void End(std::string notice);

  const std::optional<SupabaseConfig> config_;
  const Storage storage_;
  const Request request_;
  const std::function<double()> now_;
  State state_ = State::SignedOut;
  std::string notice_, rememberedEmail_;
  std::optional<AuthSession> session_;
  Answer<AuthSession> refreshing_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(); // for answers that come after this has gone
};

} // namespace som
