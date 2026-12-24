#include "test.h"
#include <algorithm>
#include "account.h"
#include "json.h"

using namespace som;
using S = std::string;
using Kind = AccountError::Kind;

namespace {

// A made-up project; tests never contact Supabase.
const S kRef = "abcdefghijklmnopqrst", kKey = "sb_publishable_testkey123", kUser = "8c1f1b8e-6a35-4d4e-9d7c-3f1f7a0e2b11";
const S kBase = "https://" + kRef + ".supabase.co";

net::Response Reply(int status, S body = "{}") { net::Response r; r.status = status; r.body = std::move(body); return r; }
net::Response NoConnection() { net::Response r; r.error = net::Error::Offline; return r; }
net::Response TokenReply(const S& access, const S& refresh, double expiresAt, const S& email = "listener@example.com") {
  json::Value user = json::Value::Object(), root = json::Value::Object();
  user.Set("id", "8C1F1B8E-6A35-4D4E-9D7C-3F1F7A0E2B11").Set("email", email);
  root.Set("access_token", access).Set("refresh_token", refresh).Set("token_type", "bearer").Set("expires_in", 3600).Set("expires_at", expiresAt).Set("user", user);
  return Reply(200, json::Write(root));
}

S Path(const net::Request& r) { const S rest = r.url.substr(r.url.find('/', 8)); return rest.substr(0, rest.find('?')); }
bool Has(const net::Request& r, const S& query) { return r.url.find(query) != S::npos; }
S Header(const net::Request& r, const S& name) { for (const auto& [key, value] : r.headers) if (key == name) return value; return {}; }

// Answers the account's requests from a script and records them.
struct FakeAuth {
  std::vector<net::Request> requests;
  std::function<net::Response(const net::Request&)> handler = [](const net::Request&) { return Reply(500); };
  bool holdNext = false; // the next request waits here until the test opens it
  std::optional<async::Promise<>> gate;
  double now = 1'800'000'000;

  Task<net::Response> Respond(net::Request request) {
    requests.push_back(request);
    if (std::exchange(holdNext, false)) { gate.emplace(); co_await gate->GetTask(); }
    co_return handler(request);
  }
  std::unique_ptr<Account> Make(Account::Storage storage = Account::Storage::Memory()) {
    return std::make_unique<Account>(SupabaseConfig::Make(kRef, kKey), std::move(storage), [this](net::Request r) { return Respond(std::move(r)); }, [this] { return now; });
  }
  json::Value Body(size_t i) const { return json::Value::Parse(requests.at(i).body); }
  std::vector<S> Paths() const { std::vector<S> out; for (const auto& r : requests) out.push_back(Path(r)); return out; }
};

Account::Storage Saved(double expiresAt) {
  auto storage = Account::Storage::Memory();
  storage.saveSession(AuthSession{"old-access", "old-refresh", expiresAt, {kUser, "listener@example.com"}}.Write());
  storage.saveEmail("listener@example.com");
  return storage;
}
template <class T> std::optional<AccountError> ErrorOf(Account::Answer<T> task) { const auto r = test::Wait(task); return r ? std::nullopt : std::optional(r.Error()); }

} // namespace

TEST(account, AcceptsOnlyAProjectRefAndAPublishableKey) {
  const auto good = SupabaseConfig::Make(kRef, kKey);
  REQUIRE(good.has_value());
  CHECK_EQ(good->url, kBase);
  CHECK(SupabaseConfig::Make(" " + kRef + "\n", " " + kKey + " ") == good);
  // A secret key or the legacy service-role JWT would bypass row-level security if shipped.
  CHECK(!SupabaseConfig::Make(kRef, "sb_secret_abc123"));
  CHECK(!SupabaseConfig::Make(kRef, "eyJhbGciOiJIUzI1NiJ9.eyJyb2xlIjoic2VydmljZV9yb2xlIn0.x"));
  // An unfilled build setting, an empty value or a bare prefix.
  CHECK(!SupabaseConfig::Make("$(SOM_SUPABASE_PROJECT)", "$(SOM_SUPABASE_KEY)"));
  CHECK(!SupabaseConfig::Make("", ""));
  CHECK(!SupabaseConfig::Make(kRef, "sb_publishable_"));
  // A ref that would point the app somewhere other than a Supabase project.
  CHECK(!SupabaseConfig::Make("evil.example.com/abc", kKey));
  CHECK(!SupabaseConfig::Make("ABCDEFGHIJKLMNOPQRST", kKey));
}

TEST(account, InviteCodesAreEightCharactersWithoutLookalikes) {
  for (const char* code : {"K7MQ2XWD", "k7mq-2xwd", " k7mq 2xwd \n"}) CHECK_EQ(NormalizeInviteCode(code).value_or(""), S("K7MQ2XWD"));
  // I, O, 0 and 1 are never issued.
  for (const char* code : {"K7MQ2XW", "K7MQ2XWDE", "K7MQ2XWO", "K7MQ2XWI", "K7MQ2XW0", "K7MQ2XW1", "K7MQ2XW!", ""}) CHECK(!NormalizeInviteCode(code));
}

TEST(account, SigningInKeepsTheSessionAndRemembersTheEmail) {
  FakeAuth auth;
  const auto storage = Account::Storage::Memory();
  auth.handler = [&](const net::Request&) { return TokenReply("access-1", "refresh-1", auth.now + 3600); };
  const auto account = auth.Make(storage);
  std::vector<Account::State> changes;
  account->onChange = [&] { changes.push_back(account->GetState()); };
  CHECK(account->GetState() == Account::State::SignedOut);

  CHECK(!ErrorOf(account->SignIn("  Listener@Example.com ", "correct horse")));
  REQUIRE(auth.requests.size() == 1);
  const net::Request& request = auth.requests[0];
  CHECK_EQ(request.method, S("POST"));
  CHECK_EQ(request.url, kBase + "/auth/v1/token?grant_type=password");
  CHECK_EQ(Header(request, "apikey"), kKey);
  // The publishable key is not a JWT and must never be sent as one.
  CHECK_EQ(Header(request, "Authorization"), S());
  CHECK_EQ(auth.Body(0)["email"].Str(), S("listener@example.com"));

  REQUIRE(account->User());
  CHECK(*account->User() == (AuthUser{kUser, "listener@example.com"}));
  CHECK(changes == std::vector{Account::State::SignedIn});
  CHECK_EQ(account->RememberedEmail(), S("listener@example.com"));
  CHECK_EQ(account->User()->Initial(), S("L"));
  CHECK_EQ(test::Wait(account->AccessToken()).Value(), S("access-1"));
  CHECK_EQ(auth.requests.size(), size_t(1));

  // A later launch signs straight in from what was kept, without asking the server.
  const auto relaunched = auth.Make(storage);
  CHECK(relaunched->User() && *relaunched->User() == *account->User());
  CHECK_EQ(relaunched->RememberedEmail(), S("listener@example.com"));
  CHECK_EQ(auth.requests.size(), size_t(1));
}

TEST(account, SignInFailuresAreExplainedAndLeaveYouSignedOut) {
  FakeAuth auth;
  const auto account = auth.Make();
  const std::vector<std::pair<net::Response, AccountError>> cases = {
    {Reply(400, R"json({"code":400,"error_code":"invalid_credentials","msg":"Invalid login credentials"})json"), {Kind::InvalidCredentials, ""}},
    {Reply(400, R"json({"error":"invalid_grant","error_description":"Invalid login credentials"})json"), {Kind::InvalidCredentials, ""}},
    {Reply(400, R"json({"error_code":"email_not_confirmed","msg":"Email not confirmed"})json"), {Kind::EmailNotConfirmed, ""}},
    {Reply(429, R"json({"error_code":"over_request_rate_limit"})json"), {Kind::RateLimited, ""}},
    {Reply(502), {Kind::Server, "som's account service isn't responding. Try again in a moment."}},
    {NoConnection(), {Kind::Offline, ""}},
  };
  for (const auto& [reply, expected] : cases) {
    auth.handler = [&](const net::Request&) { return reply; };
    CHECK(ErrorOf(account->SignIn("listener@example.com", "pw")) == expected);
    CHECK(account->GetState() == Account::State::SignedOut);
  }
  const size_t before = auth.requests.size();
  CHECK(ErrorOf(account->SignIn("not an email", "pw")) == (AccountError{Kind::InvalidEmail, ""}));
  CHECK(ErrorOf(account->SignIn("listener@example.com", "")) == (AccountError{Kind::InvalidCredentials, ""}));
  CHECK_EQ(auth.requests.size(), before);
  for (const char* email : {"a@b", "@b.co", "a@.co", "a@b.", "a@b@c.co", "a b@c.co", ""}) CHECK(!Account::IsPlausible(email));
  CHECK(Account::IsPlausible("a@b.co"));
}

TEST(account, AStaleTokenIsRefreshedOnceEvenWhenAskedTwice) {
  FakeAuth auth;
  const auto storage = Saved(auth.now + 30);
  const auto account = auth.Make(storage);
  auth.handler = [&](const net::Request& r) { CHECK(Has(r, "grant_type=refresh_token")); return TokenReply("access-2", "refresh-2", auth.now + 3600); };
  auth.holdNext = true;
  const auto first = account->AccessToken(), second = account->AccessToken();
  REQUIRE(auth.gate.has_value());
  auth.gate->Resolve();
  CHECK_EQ(test::Wait(first).Value(), S("access-2"));
  CHECK_EQ(test::Wait(second).Value(), S("access-2"));
  CHECK_EQ(auth.requests.size(), size_t(1));
  CHECK_EQ(auth.Body(0)["refresh_token"].Str(), S("old-refresh"));
  // The rotated refresh token is what a later launch will use.
  const auto kept = AuthSession::Read(storage.loadSession().value_or(""));
  CHECK(kept && kept->refreshToken == "refresh-2" && kept->accessToken == "access-2" && kept->user.id == kUser);
}

TEST(account, ARefusedRefreshSignsOutButAnOfflineOneDoesNot) {
  FakeAuth auth;
  const auto storage = Saved(auth.now - 10);
  const auto account = auth.Make(storage);
  std::vector<Account::State> changes;
  account->onChange = [&] { changes.push_back(account->GetState()); };
  // No connection: stay signed in and keep the session for later.
  auth.handler = [](const net::Request&) { return NoConnection(); };
  CHECK(ErrorOf(account->AccessToken()) == (AccountError{Kind::Offline, ""}));
  CHECK(account->User() && account->User()->id == kUser && storage.loadSession() && changes.empty());
  // The server no longer knows the refresh token: sign out and say why.
  auth.handler = [](const net::Request&) { return Reply(400, R"({"error_code":"refresh_token_not_found","msg":"Invalid Refresh Token"})"); };
  CHECK(ErrorOf(account->AccessToken()) == (AccountError{Kind::SessionEnded, ""}));
  CHECK(account->GetState() == Account::State::SignedOut && !storage.loadSession());
  CHECK_EQ(account->Notice(), S("You've been signed out. Sign in again to keep listening."));
  CHECK(changes == std::vector{Account::State::SignedOut});
  // The email is still there to sign back in with.
  CHECK_EQ(account->RememberedEmail(), S("listener@example.com"));
}

TEST(account, SignedRequestsRetryOnceWithAFreshToken) {
  FakeAuth auth;
  const auto account = auth.Make(Saved(auth.now + 3600));
  auth.handler = [&](const net::Request& r) {
    if (Path(r) == "/auth/v1/token") return TokenReply("access-2", "refresh-2", auth.now + 3600);
    return Header(r, "Authorization") == "Bearer access-2" ? Reply(200, "[]") : Reply(401, R"({"code":"PGRST303"})");
  };
  net::Request target;
  target.url = kBase + "/rest/v1/playlists";
  const auto answer = test::Wait(account->Authorized(target));
  CHECK(answer && answer.Value().status == 200);
  CHECK_EQ(auth.Paths(), (std::vector<S>{"/rest/v1/playlists", "/auth/v1/token", "/rest/v1/playlists"}));
  CHECK_EQ(Header(auth.requests[0], "Authorization"), S("Bearer old-access"));
  CHECK_EQ(Header(auth.requests[0], "apikey"), kKey);
  CHECK_EQ(Header(auth.requests[2], "Authorization"), S("Bearer access-2"));
}

TEST(account, SigningUpChecksTheInviteThenSignsIn) {
  FakeAuth auth;
  const auto account = auth.Make();
  const auto signUp = [&](const char* email, const char* password, const char* code) { return ErrorOf(account->SignUp(email, password, code)); };
  // A malformed code or weak password never leaves the PC.
  CHECK(signUp("new@example.com", "long enough", "ABC") == (AccountError{Kind::InvalidInvite, "That invite code isn't valid. Codes are 8 letters and numbers."}));
  CHECK(signUp("new@example.com", "short", "k7mq-2xwd") == (AccountError{Kind::WeakPassword, "Use a password with at least 8 characters."}));
  CHECK(signUp("new@example.com", S(73, 'a').c_str(), "k7mq-2xwd") == (AccountError{Kind::WeakPassword, "Use a password with at most 72 characters."}));
  CHECK(auth.requests.empty());
  // The function's own reasons come through as they are.
  const S used = "That invite code isn't valid or has already been used.";
  auth.handler = [&](const net::Request&) { return Reply(403, "{\"error\":\"invalid_invite\",\"message\":" + json::Quote(used) + "}"); };
  CHECK(signUp("new@example.com", "long enough", "k7mq-2xwd") == (AccountError{Kind::InvalidInvite, used}));
  auth.handler = [](const net::Request&) { return Reply(409, R"({"error":"email_exists","message":"An account already exists."})"); };
  CHECK(signUp("new@example.com", "long enough", "k7mq-2xwd") == (AccountError{Kind::EmailExists, ""}));
  CHECK(account->GetState() == Account::State::SignedOut);

  auth.requests.clear();
  auth.handler = [&](const net::Request& r) { return Path(r) == "/functions/v1/signup" ? Reply(200, R"({"ok":true})") : TokenReply("access-1", "refresh-1", auth.now + 3600, "new@example.com"); };
  CHECK(!signUp("New@Example.com", "long enough", " k7mq-2xwd "));
  CHECK_EQ(auth.Paths(), (std::vector<S>{"/functions/v1/signup", "/auth/v1/token"}));
  CHECK_EQ(auth.Body(0)["inviteCode"].Str(), S("K7MQ2XWD"));
  CHECK_EQ(auth.Body(0)["email"].Str(), S("new@example.com"));
  CHECK_EQ(Header(auth.requests[0], "apikey"), kKey);
  CHECK_EQ(Header(auth.requests[0], "Authorization"), S());
  CHECK(account->User() && account->User()->email == "new@example.com");
}

TEST(account, SigningOutForgetsTheSessionEvenWhenTheServerIsUnreachable) {
  FakeAuth auth;
  const auto storage = Saved(auth.now + 3600);
  const auto account = auth.Make(storage);
  std::vector<Account::State> changes;
  account->onChange = [&] { changes.push_back(account->GetState()); };
  auth.handler = [](const net::Request&) { return NoConnection(); };
  test::Wait(account->SignOut());
  CHECK(account->GetState() == Account::State::SignedOut && account->Notice().empty() && !storage.loadSession());
  CHECK(changes == std::vector{Account::State::SignedOut});
  REQUIRE(!auth.requests.empty());
  CHECK_EQ(Path(auth.requests[0]), S("/auth/v1/logout"));
  CHECK_EQ(Header(auth.requests[0], "Authorization"), S("Bearer old-access"));
  CHECK(ErrorOf(account->AccessToken()) == (AccountError{Kind::SessionEnded, ""}));
}

TEST(account, EveryRequestStaysOnTheProjectAndOnlyCarriesThePasswordToSignIn) {
  FakeAuth auth;
  const auto account = auth.Make();
  auth.handler = [&](const net::Request& r) { return Path(r) == "/functions/v1/signup" ? Reply(200, R"({"ok":true})") : TokenReply("access-1", "refresh-1", auth.now + 30); };
  CHECK(!ErrorOf(account->SignUp("new@example.com", "unique-password-77", "K7MQ2XWD")));
  test::Wait(account->AccessToken());
  net::Request target;
  target.url = kBase + "/rest/v1/playlists";
  test::Wait(account->Authorized(target));
  test::Wait(account->SignOut());
  CHECK(auth.requests.size() >= 5);
  for (const auto& r : auth.requests) {
    CHECK(r.url.starts_with(kBase + "/"));
    CHECK(r.url.find("unique-password-77") == S::npos);
    const bool carries = r.body.find("unique-password-77") != S::npos;
    CHECK_EQ(carries, Path(r) == "/functions/v1/signup" || Has(r, "grant_type=password"));
  }
}

TEST(account, WithoutAProjectTheAppSaysSo) {
  Account account(std::nullopt, Account::Storage::Memory());
  CHECK(account.GetState() == Account::State::Unconfigured);
  const auto error = ErrorOf(account.SignIn("a@b.co", "pw"));
  CHECK(error && error->Message().find("isn't connected to an account service") != S::npos);
}

TEST(account, GoingAwayWhileARequestIsOutIsSafe) {
  FakeAuth auth;
  auth.handler = [&](const net::Request&) { return TokenReply("access-1", "refresh-1", auth.now + 3600); };
  auth.holdNext = true;
  auto account = auth.Make(Saved(auth.now - 10));
  const auto token = account->AccessToken();
  account.reset();
  auth.gate->Resolve();
  CHECK(ErrorOf(token) == (AccountError{Kind::Offline, ""}));
}
