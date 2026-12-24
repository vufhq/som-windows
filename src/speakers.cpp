// Windows' sound output (WASAPI, shared with every other program).
#include <windows.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <avrt.h>
#include <initguid.h> // defines the device class below here
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <wrl.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include "audio_player.h"

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

namespace som {
namespace {

constexpr REFERENCE_TIME kBuffer = 600'000; // 60 ms: short enough that a pause or a volume change is felt at once

struct Activation : RuntimeClass<RuntimeClassFlags<ClassicCom>, FtmBase, IActivateAudioInterfaceCompletionHandler> {
  const HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  ~Activation() { CloseHandle(done); }
  STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override { SetEvent(done); return S_OK; }
};

// "The default output", rather than whichever device that is now: Windows moves the sound along when the
// listener plugs in headphones or picks another.
ComPtr<IAudioClient> DefaultOutput() {
  LPOLESTR id = nullptr;
  if (FAILED(StringFromIID(DEVINTERFACE_AUDIO_RENDER, &id))) return nullptr;
  const auto handler = Make<Activation>();
  ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
  const HRESULT asked = ActivateAudioInterfaceAsync(id, __uuidof(IAudioClient), nullptr, handler.Get(), &operation);
  CoTaskMemFree(id);
  if (FAILED(asked) || WaitForSingleObject(handler->done, 5000) != WAIT_OBJECT_0) return nullptr;
  HRESULT result = E_FAIL;
  ComPtr<IUnknown> made;
  ComPtr<IAudioClient> client;
  if (FAILED(operation->GetActivateResult(&result, &made)) || FAILED(result) || !made) return nullptr;
  made.As(&client);
  return client;
}

class Speakers : public AudioDevice {
public:
  Speakers() {
    DWORD index = 0;
    priority_ = AvSetMmThreadCharacteristicsW(L"Audio", &index);
  }
  ~Speakers() override {
    Close();
    CloseHandle(event_);
    if (priority_) AvRevertMmThreadCharacteristics(priority_);
  }

  bool Open(const AudioFormat& format) override {
    Close();
    client_ = DefaultOutput();
    if (!client_) return false;
    WAVEFORMATEXTENSIBLE wave{};
    wave.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wave.Format.nChannels = (WORD)format.channels;
    wave.Format.nSamplesPerSec = (DWORD)format.rate;
    wave.Format.wBitsPerSample = 32;
    wave.Format.nBlockAlign = (WORD)(format.channels * 4);
    wave.Format.nAvgBytesPerSec = wave.Format.nSamplesPerSec * wave.Format.nBlockAlign;
    wave.Format.cbSize = sizeof wave - sizeof wave.Format;
    wave.Samples.wValidBitsPerSample = 32;
    wave.dwChannelMask = format.mask ? format.mask : format.channels == 1 ? KSAUDIO_SPEAKER_MONO : format.channels == 2 ? KSAUDIO_SPEAKER_STEREO
                       : format.channels == 6 ? KSAUDIO_SPEAKER_5POINT1 : format.channels == 8 ? KSAUDIO_SPEAKER_7POINT1_SURROUND : 0;
    wave.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    ComPtr<IAudioClient2> client2;
    if (SUCCEEDED(client_.As(&client2))) {
      AudioClientProperties properties{sizeof properties};
      properties.eCategory = AudioCategory_Media;
      client2->SetClientProperties(&properties);
    }
    // Windows converts the song's own rate and channels to the device's.
    constexpr DWORD kFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (FAILED(client_->Initialize(AUDCLNT_SHAREMODE_SHARED, kFlags, kBuffer, 0, &wave.Format, nullptr)) || FAILED(client_->SetEventHandle(event_)) ||
        FAILED(client_->GetBufferSize(&size_)) || FAILED(client_->GetService(IID_PPV_ARGS(&render_)))) {
      Close();
      return false;
    }
    ComPtr<IAudioSessionControl> session;
    if (SUCCEEDED(client_->GetService(IID_PPV_ARGS(&session)))) session->SetDisplayName(L"som", nullptr); // in the volume mixer
    block_ = wave.Format.nBlockAlign;
    return true;
  }

  int Queued() override {
    UINT32 queued = 0;
    if (!client_ || lost_ || FAILED(client_->GetCurrentPadding(&queued))) return -1;
    return (int)queued;
  }
  int Room() override { return std::max(0, (int)size_ - std::max(0, Queued())); }

  void Write(const float* samples, int frames) override {
    BYTE* to = nullptr;
    if (FAILED(render_->GetBuffer((UINT32)frames, &to))) { lost_ = true; return; }
    std::memcpy(to, samples, (size_t)frames * block_);
    render_->ReleaseBuffer((UINT32)frames, 0);
  }
  void Start() override { if (client_ && FAILED(client_->Start())) lost_ = true; }
  void Stop() override { if (client_) client_->Stop(); }
  void Clear() override { if (client_) client_->Reset(); }
  void Wait() override { WaitForSingleObject(event_, 100); }

private:
  void Close() {
    if (client_) client_->Stop();
    render_.Reset();
    client_.Reset();
    lost_ = false;
  }

  const HANDLE event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  HANDLE priority_ = nullptr;
  ComPtr<IAudioClient> client_;
  ComPtr<IAudioRenderClient> render_;
  UINT32 size_ = 0;
  int block_ = 0;
  bool lost_ = false;
};

} // namespace

std::unique_ptr<AudioDevice> MakeSpeakers() { return std::make_unique<Speakers>(); }

} // namespace som
