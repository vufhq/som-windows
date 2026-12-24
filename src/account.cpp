#include "account.h"
#include <algorithm>
#include <cstdlib>
#include "dates.h"
#include "json.h"
#include "text.h"

namespace som {
namespace {

AccountError Failure(AccountError::Kind kind, std::string text = {}) { return {kind, std::move(text)}; }
std::string Bearer(const std::string& token) { return "Bearer " + token; }
void SetHeader(net::Headers& headers, const std::string& name, std::string value) {
  for (auto& [key, old] : headers) if (key == name) { old = std::move(value); return; }
  headers.emplace_back(name, std::move(value));
}

} // namespace

// --- Values -----------------------------------------------------------------------------------------

std::optional<SupabaseConfig> SupabaseConfig::Make(std::string_view projectText, std::string_view keyText) {
  const std::string project = text::TrimLines(projectText), key = text::TrimLines(keyText);
  constexpr std::string_view kPrefix = "sb_publishable_";
  const bool ref = project.size() == 20 && std::all_of(project.begin(), project.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); });
  const bool publishable = key.starts_with(kPrefix) && key.size() > kPrefix.size() && std::all_of(key.begin(), key.end(), [](char c) { return c > ' ' && c < 0x7F; });
  if (!ref || !publishable) return std::nullopt;
  return SupabaseConfig{"https://" + project + ".supabase.co", key};
}

std::optional<SupabaseConfig> SupabaseConfig::FromBuild() {
#ifdef SOM_DEVELOPMENT
  // Only in builds made with the tests, and only for a fake service on this PC.
  char port[8] = {};
  size_t n = 0;
  if (getenv_s(&n, port, sizeof port, "SOM_FAKE_ACCOUNT_PORT") == 0 && n > 1) return SupabaseConfig{"http://127.0.0.1:" + std::to_string(atoi(port)), "sb_publishable_fake"};
#endif
  return Make(SOM_SUPABASE_PROJECT, SOM_SUPABASE_KEY);
}

std::string AuthUser::Initial() const { return email.empty() ? "?" : text::Upper(text::Prefix(email, 1)); }

std::string AuthSession::Write() const {
  json::Value person = json::Value::Object(), root = json::Value::Object();
  person.Set("id", user.id).Set("email", user.email);
  root.Set("accessToken", accessToken).Set("refreshToken", refreshToken).Set("expiresAt", expiresAt).Set("user", person);
  return json::Write(root);
}

std::optional<AuthSession> AuthSession::Read(std::string_view text) {
  const json::Value root = json::Value::Parse(text);
  const json::Value& user = root["user"];
  if (!root["accessToken"].IsString() || !root["refreshToken"].IsString() || !root["expiresAt"].IsNumber() || !user["id"].IsString() || !user["email"].IsString()) return std::nullopt;
  return AuthSession{root["accessToken"].Str(), root["refreshToken"].Str(), root["expiresAt"].Num(), {user["id"].Str(), user["email"].Str()}};
}

std::optional<std::string> NormalizeInviteCode(std::string_view raw) {
  constexpr std::string_view kAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  const std::string upper = text::Upper(raw);
  std::string code;
  for (size_t at = 0; at < upper.size();) {
    const size_t from = at;
    text::Next(upper, at);
    const std::string_view c(upper.data() + from, at - from);
    if (c == "-" || text::HasSpace(c)) continue;
    if (c.size() != 1 || kAlphabet.find(c[0]) == kAlphabet.npos) return std::nullopt;
    code += c;
  }
  return code.size() == 8 ? std::optional(code) : std::nullopt;
}

std::string AccountError::Message() const {
  switch (kind) {
    case Kind::NotConfigured: return "This build of som isn't connected to an account service. Add config/supabase.conf and build again.";
    case Kind::InvalidEmail: return "Enter a valid email address.";
    case Kind::InvalidCredentials: return "That email and password don't match.";
    case Kind::EmailNotConfirmed: return "This account's email address hasn't been confirmed yet.";
    case Kind::EmailExists: return "An account already exists for this email. Sign in instead.";
    case Kind::RateLimited: return "Too many tries. Wait a minute, then try again.";
    case Kind::Offline: return "som can't reach its account service. Check your connection and try again.";
    case Kind::SessionEnded: return "You've been signed out. Sign in again to keep listening.";
    case Kind::WeakPassword: case Kind::InvalidInvite: case Kind::Server: break;
  }
  return text;
}

Account::Storage Account::Storage::Memory() {
  struct Box { std::optional<std::string> session; std::string email; };
  const auto box = std::make_shared<Box>();
  return {[box] { return box->session; }, [box](std::optional<std::string> s) { box->session = std::move(s); }, [box] { return box->email; }, [box](const std::string& e) { box->email = e; }};
}

// --- Signing in and out -----------------------------------------------------------------------------

Account::Account(std::optional<SupabaseConfig> config, Storage storage, Request request, std::function<double()> now)
    : config_(std::move(config)), storage_(std::move(storage)),
      request_(request ? std::move(request) : [](net::Request r) { return net::Fetch(net::Client::Account, std::move(r)); }),
      now_(now ? std::move(now) : dates::Now), rememberedEmail_(storage_.loadEmail()) {
  if (!config_) { state_ = State::Unconfigured; return; }
  if (const auto saved = storage_.loadSession()) session_ = AuthSession::Read(*saved);
  if (session_) state_ = State::SignedIn;
}

Account::Answer<void> Account::SignIn(std::string rawEmail, std::string password) {
  if (!config_) co_return Failure(Kind::NotConfigured);
  const std::string email = NormalizeEmail(rawEmail);
  if (!IsPlausible(email)) co_return Failure(Kind::InvalidEmail);
  if (password.empty()) co_return Failure(Kind::InvalidCredentials);
  json::Value body = json::Value::Object();
  body.Set("email", email).Set("password", password);
  const std::weak_ptr<int> alive = alive_;
  const auto fresh = co_await Token("password", json::Write(body));
  if (alive.expired()) co_return Failure(Kind::Offline);
  if (!fresh) co_return fresh.Error();
  rememberedEmail_ = email;
  storage_.saveEmail(email);
  notice_.clear();
  Adopt(fresh.Value());
  co_return Result<void, AccountError>();
}

Account::Answer<void> Account::SignUp(std::string rawEmail, std::string password, std::string inviteCode) {
  if (!config_) co_return Failure(Kind::NotConfigured);
  const auto code = NormalizeInviteCode(inviteCode);
  if (!code) co_return Failure(Kind::InvalidInvite, "That invite code isn't valid. Codes are 8 letters and numbers.");
  const std::string email = NormalizeEmail(rawEmail);
  if (!IsPlausible(email)) co_return Failure(Kind::InvalidEmail);
  if (text::Length(password) < 8) co_return Failure(Kind::WeakPassword, "Use a password with at least 8 characters.");
  if (password.size() > 72) co_return Failure(Kind::WeakPassword, "Use a password with at most 72 characters.");

  json::Value body = json::Value::Object();
  body.Set("email", email).Set("password", password).Set("inviteCode", *code);
  const std::weak_ptr<int> alive = alive_;
  const auto answer = co_await Perform(Post("/functions/v1/signup", json::Write(body)));
  if (alive.expired()) co_return Failure(Kind::Offline);
  if (!answer) co_return answer.Error();
  const net::Response& response = answer.Value();
  if (response.status < 200 || response.status > 299) {
    const json::Value failure = json::Value::Parse(response.body);
    const std::string message = failure["message"].Str("Your account couldn't be created. Try again in a moment."), reason = failure["error"].Str();
    if (reason == "invalid_invite") co_return Failure(Kind::InvalidInvite, message);
    if (reason == "email_exists") co_return Failure(Kind::EmailExists);
    if (reason == "weak_password") co_return Failure(Kind::WeakPassword, message);
    if (reason == "invalid_email") co_return Failure(Kind::InvalidEmail);
    co_return response.status == 429 ? Failure(Kind::RateLimited) : Failure(Kind::Server, message);
  }
  co_return co_await SignIn(email, password);
}

Task<void> Account::SignOut() {
  const std::string token = session_ ? session_->accessToken : "";
  End("");
  if (!config_ || token.empty()) co_return;
  net::Request post = Post("/auth/v1/logout?scope=local");
  SetHeader(post.headers, "Authorization", Bearer(token));
  co_await request_(std::move(post));
}

Task<void> Account::Resume() {
  if (session_ && session_->expiresAt - now_() <= kRefreshMargin) co_await Refresh();
}

// --- Signed requests --------------------------------------------------------------------------------

Account::Answer<std::string> Account::AccessToken() {
  if (!config_) co_return Failure(Kind::NotConfigured);
  if (!session_) co_return Failure(Kind::SessionEnded);
  if (session_->expiresAt - now_() > kRefreshMargin) co_return session_->accessToken;
  const auto fresh = co_await Refresh();
  if (!fresh) co_return fresh.Error();
  co_return fresh.Value().accessToken;
}

Account::Answer<net::Response> Account::Authorized(net::Request request) {
  if (!config_) co_return Failure(Kind::NotConfigured);
  const std::weak_ptr<int> alive = alive_;
  SetHeader(request.headers, "apikey", config_->publishableKey);
  const auto token = co_await AccessToken();
  if (!token) co_return token.Error();
  if (alive.expired()) co_return Failure(Kind::Offline);
  SetHeader(request.headers, "Authorization", Bearer(token.Value()));
  auto answer = co_await Perform(request);
  if (!answer || answer.Value().status != 401) co_return answer;
  if (alive.expired()) co_return Failure(Kind::Offline);
  const auto fresh = co_await Refresh();
  if (!fresh) co_return fresh.Error();
  if (alive.expired()) co_return Failure(Kind::Offline);
  SetHeader(request.headers, "Authorization", Bearer(fresh.Value().accessToken));
  co_return co_await Perform(std::move(request));
}

// --- Tokens -----------------------------------------------------------------------------------------

Account::Answer<AuthSession> Account::Refresh() {
  if (refreshing_) co_return co_await refreshing_; // one at a time: a refresh token works once
  if (!config_ || !session_) co_return Failure(Kind::SessionEnded);
  const std::string current = session_->refreshToken;
  json::Value body = json::Value::Object();
  body.Set("refresh_token", current);
  const std::weak_ptr<int> alive = alive_;
  const auto asked = refreshing_ = Token("refresh_token", json::Write(body));
  const auto fresh = co_await asked;
  if (alive.expired()) co_return Failure(Kind::Offline);
  if (refreshing_ == asked) refreshing_ = {};
  // Signed out, or signed in as someone else, while this was on its way.
  const bool same = session_ && session_->refreshToken == current;
  if (!fresh) {
    const bool refused = fresh.Error().kind == Kind::SessionEnded || fresh.Error().kind == Kind::InvalidCredentials;
    if (!refused || !same) co_return fresh.Error();
    End(Failure(Kind::SessionEnded).Message());
    co_return Failure(Kind::SessionEnded);
  }
  if (!same) co_return Failure(Kind::SessionEnded);
  Adopt(fresh.Value());
  co_return fresh.Value();
}

Account::Answer<AuthSession> Account::Token(std::string grant, std::string body) {
  const auto now = now_;
  const auto answer = co_await Perform(Post("/auth/v1/token?grant_type=" + grant, std::move(body)));
  if (!answer) co_return answer.Error();
  const net::Response& response = answer.Value();
  if (response.status < 200 || response.status > 299) co_return AuthError(response.status, response.body, grant == "refresh_token");
  const auto session = ParseSession(response.body, now());
  if (!session) co_return Failure(Kind::Server, "som's account service sent an answer it couldn't read.");
  co_return *session;
}

Account::Answer<net::Response> Account::Perform(net::Request request) {
  const net::Response response = co_await request_(std::move(request));
  if (response.error != net::Error::None) co_return Failure(Kind::Offline);
  co_return response;
}

net::Request Account::Post(const std::string& path, std::string body) const {
  net::Request request;
  request.url = config_->url + path;
  request.method = "POST";
  request.headers = {{"apikey", config_->publishableKey}};
  if (!body.empty()) request.headers.emplace_back("Content-Type", "application/json");
  request.body = std::move(body);
  return request;
}

void Account::Adopt(const AuthSession& fresh) {
  const bool changed = !session_ || session_->user != fresh.user;
  session_ = fresh;
  storage_.saveSession(fresh.Write());
  state_ = State::SignedIn;
  if (changed && onChange) onChange();
}

void Account::End(std::string notice) {
  refreshing_ = {};
  const bool wasSignedIn = session_.has_value();
  session_.reset();
  storage_.saveSession(std::nullopt);
  notice_ = std::move(notice);
  state_ = config_ ? State::SignedOut : State::Unconfigured;
  if (wasSignedIn && onChange) onChange();
}

// --- Reading answers --------------------------------------------------------------------------------

std::optional<AuthSession> Account::ParseSession(const std::string& body, double now) {
  const json::Value root = json::Value::Parse(body);
  const json::Value& user = root["user"];
  if (!root["access_token"].IsString() || !root["refresh_token"].IsString() || !user["id"].IsString()) return std::nullopt;
  AuthSession session{root["access_token"].Str(), root["refresh_token"].Str(), 0, {text::Lower(user["id"].Str()), user["email"].Str()}};
  if (session.accessToken.empty() || session.refreshToken.empty()) return std::nullopt;
  session.expiresAt = root["expires_at"].IsNumber() ? root["expires_at"].Num() : now + root["expires_in"].Num(3600);
  return session;
}

// Supabase Auth answers with { error_code, msg } or the older { error, error_description }.
AccountError Account::AuthError(int status, const std::string& body, bool refreshing) {
  const json::Value root = json::Value::Parse(body);
  const std::string code = root["error_code"].Str(root["error"].Str());
  if (status == 429 || code == "over_request_rate_limit") return Failure(Kind::RateLimited);
  if (status >= 500) return Failure(Kind::Server, "som's account service isn't responding. Try again in a moment.");
  if (refreshing) return Failure(Kind::SessionEnded);
  if (code == "email_not_confirmed") return Failure(Kind::EmailNotConfirmed);
  if (code == "invalid_credentials" || code == "invalid_grant" || code == "user_not_found") return Failure(Kind::InvalidCredentials);
  if (code == "validation_failed" || code == "email_address_invalid") return Failure(Kind::InvalidEmail);
  if (status == 400) return Failure(Kind::InvalidCredentials);
  return Failure(Kind::Server, root["msg"].Str(root["error_description"].Str("Signing in didn't work. Try again.")));
}

std::string Account::NormalizeEmail(std::string_view email) { return text::Lower(text::TrimLines(email)); }

bool Account::IsPlausible(const std::string& email) {
  const size_t at = email.find('@');
  if (at == email.npos || at == 0 || email.find('@', at + 1) != email.npos || text::Length(email) > 254 || text::HasSpace(email)) return false;
  const std::string_view domain = std::string_view(email).substr(at + 1);
  return domain.find('.') != domain.npos && !domain.starts_with('.') && !domain.ends_with('.');
}

} // namespace som
