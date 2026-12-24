#include "fake_account.h"
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <set>

using som::json::Value;

namespace fake {
namespace {

std::string AfterEquals(const std::string& filter) { return filter.starts_with("eq.") ? filter.substr(3) : ""; }

// The rows of an `id=eq.…` or `id=in.(…,…)` filter.
std::set<std::string> Ids(const std::string& filter) {
  if (!filter.starts_with("in.(")) return {AfterEquals(filter)};
  std::set<std::string> out;
  std::string one;
  for (const char c : filter.substr(4)) {
    if (c == ',' || c == ')') { out.insert(std::move(one)); one.clear(); }
    else one += c;
  }
  return out;
}

} // namespace

AccountServer::AccountServer(int port) {
  http_ = std::make_unique<HttpServer>([this](const HttpRequest& request, HttpReply& reply) { Handle(request, reply); }, port);
}

// The same person always gets the same ID, so a profile made yesterday still fits.
std::string AccountServer::UserId(const std::string& email) {
  uint64_t hash = 1469598103934665603ull;
  for (const unsigned char c : email) hash = (hash ^ c) * 1099511628211ull;
  char id[40];
  snprintf(id, sizeof id, "%08x-0000-4000-8000-%012llx", (unsigned)(hash >> 32), (unsigned long long)(hash & 0xFFFFFFFFFFFFull));
  return id;
}

std::string AccountServer::Now() { // later on every call, so "most recently changed first" is certain
  const time_t now = time(nullptr) + ++serial_;
  tm parts{};
  gmtime_s(&parts, &now);
  char text[40];
  strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%S.000000+00:00", &parts);
  return text;
}

std::vector<std::string> AccountServer::PlaylistNames(const std::string& email) const {
  std::lock_guard lock(mutex_);
  std::vector<std::string> out;
  for (const auto& [owner, row] : playlists_) if (owner == UserId(email)) out.push_back(row["name"].Str());
  return out;
}

void AccountServer::AddPlaylist(const std::string& email, const std::string& id, const std::string& name) {
  std::lock_guard lock(mutex_);
  const std::string now = Now();
  playlists_.emplace_back(UserId(email), Value::Object().Set("id", id).Set("name", name).Set("description", "").Set("created_at", now).Set("updated_at", now));
}

void AccountServer::Handle(const HttpRequest& request, HttpReply& reply) {
  if (delay > 0) reply.Wait(delay);
  const auto answer = [&](int status, const Value& body) { reply.Full(status, "application/json", som::json::Write(body)); };
  if (request.Header("apikey").empty()) return answer(401, Value::Object().Set("message", "No API key found in request"));
  const Value body = Value::Parse(request.body);
  if (request.path == "/auth/v1/token") {
    std::string email;
    {
      std::lock_guard lock(mutex_);
      if (request.query.at("grant_type") == "refresh_token") {
        const std::string token = body["refresh_token"].Str(), prefix = "refresh.";
        const auto known = emails_.find(token.starts_with(prefix) ? token.substr(prefix.size()) : "");
        if (known != emails_.end() && !endSessions) email = known->second;
        // A server started afresh takes the token of someone it hasn't met yet.
        else if (!endSessions && token.starts_with(prefix)) email = "listener@example.com";
      } else if (body["password"].Str() != kWrongPassword) email = body["email"].Str();
      if (!email.empty()) emails_[UserId(email)] = email;
    }
    if (email.empty()) return answer(400, Value::Object().Set("code", 400).Set("error_code", "invalid_credentials").Set("msg", "Invalid login credentials"));
    const std::string id = UserId(email);
    return answer(200, Value::Object().Set("access_token", "access." + id).Set("refresh_token", "refresh." + id).Set("token_type", "bearer")
                           .Set("expires_in", tokenSeconds.load()).Set("expires_at", (int64_t)time(nullptr) + tokenSeconds)
                           .Set("user", Value::Object().Set("id", id).Set("email", email)));
  }
  if (request.path == "/functions/v1/signup") {
    if (body["inviteCode"].Str() != kInvite) return answer(403, Value::Object().Set("error", "invalid_invite").Set("message", "That invite code isn't valid or has already been used."));
    return answer(200, Value::Object().Set("ok", true));
  }
  const std::string token = request.Header("authorization"), prefix = "Bearer access.";
  if (endSessions || !token.starts_with(prefix)) return answer(401, Value::Object().Set("message", "JWT expired"));
  if (request.path == "/auth/v1/logout") { reply.Full(204, "application/json", ""); return; }
  Rest(request, reply, token.substr(prefix.size()));
}

// PostgREST, for two tables whose rows only their owner can see.
void AccountServer::Rest(const HttpRequest& request, HttpReply& reply, const std::string& user) {
  std::lock_guard lock(mutex_);
  const bool lists = request.path == "/rest/v1/playlists";
  if (!lists && request.path != "/rest/v1/playlist_tracks") { reply.Full(404, "application/json", "{}"); return; }
  auto& table = lists ? playlists_ : tracks_;
  const auto query = [&](const char* name) { const auto it = request.query.find(name); return it == request.query.end() ? std::string() : it->second; };
  const auto touch = [&](const std::string& id) { for (auto& [owner, row] : playlists_) if (row["id"].Str() == id) row.Set("updated_at", Now()); };
  if (request.method == "GET") {
    std::vector<Value> rows;
    for (const auto& [owner, row] : table) if (owner == user) rows.push_back(row);
    std::stable_sort(rows.begin(), rows.end(), [&](const Value& a, const Value& b) {
      if (lists) return a["updated_at"].Str() > b["updated_at"].Str();
      return a["playlist_id"].Str() != b["playlist_id"].Str() ? a["playlist_id"].Str() < b["playlist_id"].Str() : a["position"].Num() < b["position"].Num();
    });
    const size_t offset = std::min(rows.size(), (size_t)atoi(query("offset").c_str())), limit = query("limit").empty() ? rows.size() : (size_t)atoi(query("limit").c_str());
    Value page = Value::Array();
    for (size_t i = offset; i < rows.size() && i < offset + limit; ++i) page.Push(rows[i]);
    reply.Full(200, "application/json", som::json::Write(page));
    return;
  }
  const Value body = Value::Parse(request.body);
  if (request.method == "POST") {
    for (Value row : body.Items()) {
      const std::string id = row["id"].Str();
      if (std::any_of(table.begin(), table.end(), [&](const auto& r) { return r.second["id"].Str() == id; })) continue;
      const std::string now = Now();
      if (lists) row.Set("created_at", now).Set("updated_at", now);
      else row.Set("added_at", now);
      table.emplace_back(user, row);
      if (!lists) touch(row["playlist_id"].Str());
    }
    reply.Full(201, "application/json", "");
    return;
  }
  const auto ids = Ids(query("id"));
  const auto mine = [&](const auto& r) { return r.first == user && ids.count(r.second["id"].Str()) > 0; };
  if (request.method == "PATCH") {
    for (auto& entry : table) {
      if (!mine(entry)) continue;
      for (const auto& [name, value] : body.Members()) entry.second.Set(name, value);
      touch(lists ? entry.second["id"].Str() : entry.second["playlist_id"].Str());
    }
  } else if (request.method == "DELETE") {
    if (!lists) for (const auto& entry : table) if (mine(entry)) touch(entry.second["playlist_id"].Str());
    std::erase_if(table, mine);
    if (lists) std::erase_if(tracks_, [&](const auto& r) { return ids.count(r.second["playlist_id"].Str()) > 0; });
  }
  reply.Full(204, "application/json", "");
}

} // namespace fake
