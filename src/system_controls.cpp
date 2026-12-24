// Windows' System Media Transport Controls, through C++/WinRT: the only part of som that uses it.
#include <unknwn.h>
#include <windows.h>
#include <shcore.h>
#include <shlwapi.h>
#include <systemmediatransportcontrolsinterop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include "now_playing.h"
#include "util.h"

namespace som {
namespace {

namespace media = winrt::Windows::Media;
namespace streams = winrt::Windows::Storage::Streams;
using winrt::Windows::Foundation::TimeSpan;

TimeSpan Span(double seconds) { return std::chrono::duration_cast<TimeSpan>(std::chrono::duration<double>(std::max(0.0, seconds))); }

streams::RandomAccessStreamReference Picture(const std::string& file) {
  winrt::com_ptr<IStream> bytes;
  bytes.attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(file.data()), (UINT)file.size()));
  if (!bytes) return nullptr;
  streams::IRandomAccessStream stream{nullptr};
  winrt::check_hresult(CreateRandomAccessStreamOverStream(bytes.get(), BSOS_DEFAULT, winrt::guid_of<streams::IRandomAccessStream>(), winrt::put_abi(stream)));
  return streams::RandomAccessStreamReference::CreateFromStream(stream);
}

class WindowsControls : public SystemControls {
public:
  explicit WindowsControls(HWND window) {
    const auto interop = winrt::get_activation_factory<media::SystemMediaTransportControls, ISystemMediaTransportControlsInterop>();
    winrt::check_hresult(interop->GetForWindow(window, winrt::guid_of<media::SystemMediaTransportControls>(), winrt::put_abi(controls_)));
    controls_.IsEnabled(false);
    controls_.IsPlayEnabled(true);
    controls_.IsPauseEnabled(true);
    controls_.IsStopEnabled(true); // a key some keyboards have; it pauses
    controls_.IsNextEnabled(true);
    controls_.IsPreviousEnabled(true);
    // Windows calls these on threads of its own.
    pressed_ = controls_.ButtonPressed([self = std::weak_ptr<WindowsControls*>(self_)](const auto&, const media::SystemMediaTransportControlsButtonPressedEventArgs& args) {
      using Its = media::SystemMediaTransportControlsButton;
      Button button;
      switch (args.Button()) {
        case Its::Play: button = Button::Play; break;
        case Its::Pause: case Its::Stop: button = Button::Pause; break;
        case Its::Next: button = Button::Next; break;
        case Its::Previous: button = Button::Previous; break;
        default: return;
      }
      async::Post([self, button] { if (const auto now = self.lock(); now && (*now)->onButton) (*now)->onButton(button); });
    });
    moved_ = controls_.PlaybackPositionChangeRequested([self = std::weak_ptr<WindowsControls*>(self_)](const auto&, const media::PlaybackPositionChangeRequestedEventArgs& args) {
      const double seconds = std::chrono::duration<double>(args.RequestedPlaybackPosition()).count();
      async::Post([self, seconds] { if (const auto now = self.lock(); now && (*now)->onSeek) (*now)->onSeek(seconds); });
    });
  }

  ~WindowsControls() override {
    Try([&] {
      controls_.ButtonPressed(pressed_);
      controls_.PlaybackPositionChangeRequested(moved_);
      controls_.IsEnabled(false);
    });
  }

  void ShowTrack(const Track& track) override {
    Try([&] {
      controls_.IsEnabled(true);
      const auto display = controls_.DisplayUpdater();
      display.Type(media::MediaPlaybackType::Music);
      const auto music = display.MusicProperties();
      music.Title(Widen(track.title));
      music.Artist(Widen(track.artist));
      music.AlbumTitle(Widen(track.album));
      display.Thumbnail(track.cover ? Picture(*track.cover) : nullptr);
      display.Update();
    });
  }

  void ShowPlaying(bool playing) override {
    Try([&] { controls_.PlaybackStatus(playing ? media::MediaPlaybackStatus::Playing : media::MediaPlaybackStatus::Paused); });
  }

  void ShowTime(double duration, double elapsed) override {
    Try([&] {
      media::SystemMediaTransportControlsTimelineProperties time;
      time.StartTime(Span(0));
      time.MinSeekTime(Span(0));
      time.MaxSeekTime(Span(duration));
      time.EndTime(Span(duration));
      time.Position(Span(std::min(elapsed, duration)));
      controls_.UpdateTimelineProperties(time);
    });
  }

  void Clear() override {
    Try([&] {
      controls_.PlaybackStatus(media::MediaPlaybackStatus::Closed);
      controls_.DisplayUpdater().ClearAll();
      controls_.DisplayUpdater().Update();
      controls_.IsEnabled(false);
    });
  }

private:
  // What Windows shows is a courtesy: if it won't, the music plays on.
  template <class F> static void Try(F fn) {
    try { fn(); } catch (const winrt::hresult_error&) {}
  }

  media::SystemMediaTransportControls controls_{nullptr};
  winrt::event_token pressed_{}, moved_{};
  std::shared_ptr<WindowsControls*> self_ = std::make_shared<WindowsControls*>(this);
};

} // namespace

std::unique_ptr<SystemControls> MakeSystemControls(void* window) {
  try {
    return std::make_unique<WindowsControls>(static_cast<HWND>(window));
  } catch (const winrt::hresult_error&) {
    return nullptr;
  }
}

} // namespace som
