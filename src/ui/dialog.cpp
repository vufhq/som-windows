#include "dialog.h"
#include <algorithm>
#include "../app_model.h"
#include "../motion.h"
#include "imgui_internal.h"

namespace som::ui {

void Dialogs::Show(Open open) {
  open_ = std::move(open);
  name_.clear();
  description_.clear();
  openedAt_ = Now();
  height_ = 0;
  focus_ = std::holds_alternative<Editor>(open_) ? 1 : 0;
}

void Dialogs::RenamePlaylist(const AppModel& app, const Uuid& id) {
  const Playlist* playlist = app.playlists.Find(id);
  if (!playlist) return;
  const std::string name = playlist->name, description = playlist->description;
  Show(Editor{id, {}});
  name_ = name;
  description_ = description;
}

void Dialogs::DeletePlaylist(AppModel& app, const Uuid& id, std::function<void()> deleted) {
  const Playlist* playlist = app.playlists.Find(id);
  if (!playlist) return;
  Ask({"Delete \u201C" + playlist->name + "\u201D?", "It's removed from your account on every device.", "Delete playlist", [&app, id, deleted = std::move(deleted)] {
         app.playlists.Delete(id);
         if (deleted) deleted();
       }});
}

void Dialogs::Commit(AppModel& app) {
  const Open was = std::exchange(open_, {});
  if (const auto* question = std::get_if<Question>(&was)) return question->confirmed();
  const Editor& editor = std::get<Editor>(was);
  if (editor.renaming) return app.playlists.Rename(*editor.renaming, name_, description_);
  const std::string title = Playlist::CleanName(name_).value_or("New Playlist");
  if (app.playlists.Create(title, description_, editor.songs)) app.Announce(editor.songs.empty() ? "Created " + title : "Added to " + title);
}

void Dialogs::Draw(AppModel& app) {
  if (!IsOpen()) return;
  const ImGuiIO& io = ImGui::GetIO();
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##dialog", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
  const float shown = Still() ? 1 : motion::EaseOut((float)(Now() - openedAt_) / 0.16f);
  if (shown < 1) Animate();
  Fill({0, 0, io.DisplaySize.x, io.DisplaySize.y}, look::Black(0.45f * shown));

  const auto* question = std::get_if<Question>(&open_);
  const auto* editor = std::get_if<Editor>(&open_);
  std::string title, message, action;
  if (question) {
    title = question->title;
    message = question->message;
    action = question->action;
  } else {
    title = editor->renaming ? "Rename playlist" : "New playlist";
    action = editor->renaming ? "Save" : "Create";
    if (editor->songs.size() == 1) message = "\u201C" + editor->songs[0].title + "\u201D will be its first song.";
    else if (!editor->songs.empty()) message = "It will start with " + std::to_string(editor->songs.size()) + " songs.";
  }

  bool commit = false, cancel = ImGui::IsKeyPressed(ImGuiKey_Escape);
  const float width = S(340), pad = S(20);
  const Style heading = Aligned(Sys(15, Weight::Semibold, 0), Align::Center), body = Aligned(Sys(13, Weight::Regular, 0), Align::Center);
  // As tall as what is in it, which is known once it has been laid out.
  float height = pad * 2 + Measure(title, heading, width - pad * 2).y + S(18 + 34);
  if (!message.empty()) height += S(6) + Measure(message, body, width - pad * 2).y;
  if (editor) height += S(14 + 36 + 8 + 36);
  const Group group;
  const Box box = Box::Around({Snap(io.DisplaySize.x / 2), Snap(io.DisplaySize.y / 2)}, Snap(width), Snap(height));
  Shadow(box, S(look::radius::kCard), S(30), S(12), look::Black(0.5f));
  Fill(box, look::kSurface, S(look::radius::kCard));
  Border(box, Ink(0.12f), S(look::radius::kCard));
  Flow flow{box.x + pad, box.y + pad, box.w - pad * 2};
  Paragraph(flow, Ink(1), title, heading);
  if (!message.empty()) {
    flow.Gap(6);
    Paragraph(flow, Ink(look::ink::kBody), message, body);
  }
  if (editor) {
    flow.Gap(14);
    int at = 0;
    for (std::string* value : {&name_, &description_}) {
      ++at;
      const Box field = flow.Take(S(36));
      const bool focus = focus_ == at;
      FieldLook look;
      look.hint = at == 1 ? "Name" : "Description (optional)";
      look.size = 14;
      look.focus = focus;
      const Box inner = field.Inset(S(12), 0);
      Fill(field, Ink(0.07f), S(8));
      const FieldTouch touch = Field(at == 1 ? "name" : "description", inner, *value, look);
      Border(field, Ink(touch.active ? 0.3f : 0.08f), S(8));
      commit |= touch.submitted;
      if (at == 1) flow.Gap(8);
    }
    focus_ = 0;
  } else if (Now() > openedAt_) commit |= ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
  flow.Gap(18);
  const float half = (flow.w - S(10)) / 2 / Scale();
  cancel |= Button("cancel", {flow.x, flow.y}, "Cancel", {false, false, 34, half});
  commit |= Button("commit", {flow.x + flow.w / 2 + S(5), flow.y}, action.c_str(), {!question || !question->destructive, question && question->destructive, 34, half});
  group.Scale(box.Center(), 0.96f + 0.04f * shown);
  group.Fade(shown);
  ImGui::End();
  if (cancel) { Close(); Animate(); }
  else if (commit) { Commit(app); Animate(); }
}

} // namespace som::ui
