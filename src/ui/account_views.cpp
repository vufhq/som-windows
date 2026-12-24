#include <windows.h>
#include <algorithm>
#include "../text.h"
#include "pages.h"

// Signing in, or creating an account with an invite code, and the account's menu in Home's header.
namespace som::ui {

using namespace look;

void AccountButton(Ui& ui, ImVec2 at) {
  const Id scope("account");
  const Box box{at.x, at.y, S(30), S(30)};
  const Touch t = Press("open", box);
  const Group group;
  Avatar(ui.app.account.User(), box);
  group.Fade(Dim(t));
  if (!t) return;
  std::vector<MenuItem> items;
  if (const AuthUser* user = ui.app.account.User()) {
    MenuItem who;
    who.title = "Signed in as " + user->email;
    who.enabled = false;
    items.push_back(std::move(who));
  }
  MenuItem settings, out;
  settings.title = "Settings…";
  settings.act = [&ui] { ui.settingsOpen = true; };
  out.title = "Sign Out";
  out.act = [&ui] { async::Spawn([&app = ui.app]() -> Task<void> { co_await app.SignOut(); }); };
  items.push_back(std::move(settings));
  items.push_back(MenuItem::Line());
  items.push_back(std::move(out));
  ui.menus.Open(std::move(items), box);
}

struct SignIn::State {
  bool create = false, working = false;
  std::string email, password, invite, error;
};

void SignIn::Draw(Ui& ui, const Box& view) {
  Account& account = ui.app.account;
  if (!state_) {
    state_ = std::make_shared<State>();
    state_->email = account.RememberedEmail();
  }
  State& s = *state_;
  SmokeBehind(ui, view);

  constexpr float kTitleBar = 28; // the Mac's, which the page starts under
  const float width = std::min(S(420), view.w - S(48));
  const Clip clip(view);
  Flow flow{Snap(view.x + (view.w - width) / 2), view.y + S(kTitleBar) - ScrollDown(scroll_, view, content_), width};
  const float from = flow.y;
  flow.Gap(48);
  Logotype({flow.x, flow.y}, 56);
  flow.y += Snap(S(56 * 1.193f));
  flow.Gap(10);
  Paragraph(flow, Ink(ink::kSecondary), s.create ? "You'll need an invite code from someone who runs som." : "Sign in to pick up where you left off.", Sys(17));

  flow.Gap(28);
  const Box chips = flow.Take(S(layout::kChipHeight));
  if (const bool create = ChipBar("mode", chips.Inset(-S(layout::kPagePadding), 0), {"Sign in", "Create account"}, s.create, chips_, {.inset = layout::kPagePadding}) == 1; create != s.create) {
    s.create = create;
    s.error.clear();
  }

  flow.Gap(28);
  bool submit = false;
  int next = 0;
  const auto field = [&](int number, const char* name, const char* hint, std::string& value, bool password, bool mono, const Box& box) {
    Fill(box, Ink(0.07f), S(radius::kControl));
    FieldLook look;
    look.hint = hint;
    look.password = password;
    look.mono = mono;
    look.size = 17;
    look.focus = focus_ == number;
    const FieldTouch t = Field(name, box.Inset(S(16), 0), value, look);
    Border(box, Ink(t.active ? 0.3f : 0.08f), S(radius::kControl));
    if (t.submitted) { // on to the next, or in
      if (number == 1) next = 2;
      else if (number == 2 && s.create) next = 3;
      else submit = true;
    }
  };
  field(1, "email", "Email", s.email, false, false, flow.Take(S(52)));
  flow.Gap(12);
  field(2, "password", s.create ? "Password (8 or more characters)" : "Password", s.password, true, false, flow.Take(S(52)));
  if (const float out = invite_.To(s.create ? 1.0f : 0.0f, Curve::Snappy, 0.25f); out > 0.001f) {
    const Box room = flow.Take(S(12 + 52) * std::clamp(out, 0.0f, 1.0f));
    const Clip shown({room.x, room.y, room.w, room.h});
    const Group group;
    field(3, "invite", "Invite code", s.invite, false, true, {room.x, room.Bottom() - S(52), room.w, S(52)});
    group.Fade(std::clamp(out, 0.0f, 1.0f));
  }
  focus_ = next;

  const std::string& message = s.error.empty() ? account.Notice() : s.error;
  if (!message.empty()) {
    flow.Gap(28);
    const Style style = Sys(15, Weight::Regular, 0);
    Symbol(Icon::WarningCircle, {flow.x + S(8), flow.y + type::LineHeight(style) / 2}, 15, Ink(0.9f));
    flow.y += Text({flow.x + S(24), flow.y}, Ink(0.9f), message, style, flow.w - S(24)).y;
  }

  flow.Gap(28);
  const std::optional<std::string> code = NormalizeInviteCode(s.invite);
  const bool ready = !s.working && s.email.find('@') != std::string::npos && !s.password.empty() && (!s.create || (code && text::Length(s.password) >= 8));
  const Box button = flow.Take(S(52));
  const Touch t = Press("submit", button, ready);
  Fill(button, Ink((ready || s.working ? 1 : 0.35f) * Dim(t)), button.h / 2);
  if (s.working) Spinner(button.Center(), 18, kOnInk);
  else TextIn(button, kOnInk, s.create ? "Create account" : "Sign in", Aligned(Sys(17, Weight::Semibold), Align::Center));

  flow.Gap(28);
  Paragraph(flow, Ink(ink::kMuted), s.create ? "som accounts are invite-only. Each code works once." : "Your playlists sync to your som account. Liked and recently played songs stay on this device.", Sys(13));
  flow.Gap(40);
  content_ = flow.y - from + S(kTitleBar);
  ScrollBar(scroll_, "bar", view, content_);

  if (!(submit || t.clicked) || !ready) return;
  s.working = true;
  s.error.clear();
  async::Spawn([&account, state = state_, code = code.value_or("")]() -> Task<void> {
    Result<void, AccountError> answer{AccountError{}};
    if (state->create) answer = co_await account.SignUp(state->email, state->password, code);
    else answer = co_await account.SignIn(state->email, state->password);
    if (answer) {
      SecureZeroMemory(state->password.data(), state->password.size());
      state->password.clear();
      state->invite.clear();
    } else state->error = answer.Error().Message();
    state->working = false;
  });
}

void AccountUnavailable(Ui& ui, const Box& view) {
  SmokeBehind(ui, view, 0.6f);
  const std::string message = AccountError{AccountError::Kind::NotConfigured, {}}.Message();
  const float width = std::min(S(420), view.w) - S(48), logo = Snap(S(48 * 1.193f));
  const Style style = Sys(17, Weight::Regular, 0);
  const float height = logo + S(14) + Measure(message, style, width).y;
  Flow flow{Snap(view.Center().x - width / 2), Snap(view.Center().y - height / 2), width};
  Logotype({flow.x, flow.y}, 48);
  flow.y += logo + S(14);
  Paragraph(flow, Ink(ink::kSecondary), message, style);
}

} // namespace som::ui
