#include "audio_track.h"
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include "util.h"

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

namespace som {
namespace {

using Bytes = std::vector<uint8_t>;

// Up to `size` bytes; fewer only at the end of the file. False when the server failed.
bool ReadBytes(SongStream& stream, uint64_t at, size_t size, Bytes& out) {
  out.resize(size);
  size_t got = 0;
  const auto status = stream.Read(at, reinterpret_cast<char*>(out.data()), size, &got);
  out.resize(got);
  return status == SongStream::Status::Ok;
}

uint64_t Big(const uint8_t* p, int bytes) { uint64_t v = 0; for (int i = 0; i < bytes; ++i) v = v << 8 | p[i]; return v; }

// The size of an ID3v2 tag at the start of `head`, which players skip.
uint64_t TagSize(const Bytes& head) {
  if (head.size() < 10 || std::memcmp(head.data(), "ID3", 3) != 0) return 0;
  const uint64_t size = (uint64_t)(head[6] & 0x7F) << 21 | (head[7] & 0x7F) << 14 | (head[8] & 0x7F) << 7 | (head[9] & 0x7F);
  return size + 10 + (head[5] & 0x10 ? 10 : 0);
}

} // namespace

// --- FLAC -------------------------------------------------------------------------------------------

std::optional<FlacIndex> FlacIndex::Open(SongStream& stream, uint64_t at) {
  Bytes head;
  if (!ReadBytes(stream, at, 4, head) || head.size() < 4 || std::memcmp(head.data(), "fLaC", 4) != 0) return std::nullopt;
  FlacIndex index;
  at += 4;
  for (int blocks = 0; blocks < 200; ++blocks) {
    if (!ReadBytes(stream, at, 4, head) || head.size() < 4) return std::nullopt;
    const bool last = head[0] & 0x80;
    const int type = head[0] & 0x7F;
    const size_t size = (size_t)Big(&head[1], 3);
    at += 4;
    Bytes body;
    if (type == 0 && size == 34) {
      if (!ReadBytes(stream, at, size, body) || body.size() < size) return std::nullopt;
      index.info_.assign(body.begin(), body.end());
      index.blockSize_ = Big(&body[0], 2) == Big(&body[2], 2) ? (int)Big(&body[0], 2) : 0;
      index.rate_ = (int)(Big(&body[10], 3) >> 4);
      index.samples_ = Big(&body[13], 5) & 0xF'FFFF'FFFF;
    } else if (type == 3 && size % 18 == 0 && size < 1'000'000) {
      if (!ReadBytes(stream, at, size, body) || body.size() < size) return std::nullopt;
      for (size_t i = 0; i < size; i += 18)
        if (const uint64_t sample = Big(&body[i], 8); sample != ~0ull && (index.points_.empty() || sample > index.points_.back().first))
          index.points_.emplace_back(sample, Big(&body[i + 8], 8));
    }
    at += size;
    if (last) break;
  }
  if (index.info_.empty() || index.rate_ <= 0) return std::nullopt;
  index.first_ = at;
  return index;
}

std::optional<FlacIndex::Frame> FlacIndex::ParseFrame(const uint8_t* p, size_t size) const {
  if (size < 6 || p[0] != 0xFF || (p[1] & 0xFE) != 0xF8) return std::nullopt;
  const bool variable = p[1] & 1;
  const int blockCode = p[2] >> 4, rateCode = p[2] & 15, channels = p[3] >> 4, bits = (p[3] >> 1) & 7;
  if (blockCode == 0 || rateCode == 15 || channels > 10 || bits == 3 || (p[3] & 1)) return std::nullopt;
  // The number, written the way UTF-8 writes a character.
  size_t n = 4;
  uint64_t number = p[n];
  int more = 0;
  if (number >= 0x80) {
    for (int bit = 0x40; number & bit; bit >>= 1) ++more;
    if (more == 0 || more > 6) return std::nullopt;
    number &= (1u << (6 - more)) - 1;
  }
  ++n;
  for (; more > 0; --more, ++n) {
    if (n >= size || (p[n] & 0xC0) != 0x80) return std::nullopt;
    number = number << 6 | (p[n] & 0x3F);
  }
  const int blockBytes = blockCode == 6 ? 1 : blockCode == 7 ? 2 : 0, rateBytes = rateCode == 12 ? 1 : rateCode == 13 || rateCode == 14 ? 2 : 0;
  if (n + blockBytes + rateBytes >= size) return std::nullopt;
  Frame frame;
  frame.size = blockCode == 1 ? 192 : blockCode <= 5 ? 576 << (blockCode - 2) : blockBytes ? (int)Big(p + n, blockBytes) + 1 : 256 << (blockCode - 8);
  n += blockBytes + rateBytes;
  uint8_t crc = 0;
  for (size_t i = 0; i < n; ++i) {
    crc ^= p[i];
    for (int bit = 0; bit < 8; ++bit) crc = (uint8_t)(crc & 0x80 ? crc << 1 ^ 0x07 : crc << 1);
  }
  if (crc != p[n]) return std::nullopt;
  frame.sample = variable ? number : number * (blockSize_ ? blockSize_ : frame.size);
  return frame;
}

std::optional<FramePlace> FlacIndex::Find(SongStream& stream, double seconds) const {
  const auto place = [&](uint64_t at, uint64_t sample) { return FramePlace{at, (double)sample / rate_}; };
  const auto length = stream.Length();
  if (seconds <= 0 || !samples_ || !length || *length <= first_) return place(first_, 0);
  const uint64_t target = std::min((uint64_t)(seconds * rate_), samples_ - 1);
  uint64_t low = first_, lowSample = 0, high = *length, highSample = samples_;
  for (const auto& [sample, offset] : points_) {
    const uint64_t at = first_ + offset;
    if (at >= *length) break;
    if (sample <= target) { low = at; lowSample = sample; }
    else { high = at; highSample = sample; break; }
  }
  constexpr uint64_t kLook = 64 * 1024; // longer than any frame of ordinary music
  Bytes data;
  for (int tries = 0; tries < 24; ++tries) {
    if (target - lowSample <= (uint64_t)rate_ / 4 || high <= low + kLook) break;
    // Where it would be if the sound between the two were as dense throughout, and a little before, so
    // that what is found is more often on the near side.
    const double part = (double)(target - lowSample) / (double)(highSample - lowSample);
    uint64_t guess = low + (uint64_t)(part * (double)(high - low));
    guess = std::clamp(guess > kLook / 2 ? guess - kLook / 2 : 0, low + 1, high - 1);
    if (!ReadBytes(stream, guess, (size_t)std::min(kLook, high - guess), data)) return std::nullopt;
    std::optional<Frame> frame;
    size_t i = 0;
    for (; i + 16 < data.size(); ++i) {
      if (data[i] != 0xFF) continue;
      frame = ParseFrame(&data[i], data.size() - i);
      // One that looks right by chance would hardly be in between too.
      if (frame && frame->sample > lowSample && frame->sample < highSample) break;
      frame.reset();
    }
    if (!frame) { high = guess; continue; }
    if (frame->sample <= target) { low = guess + i; lowSample = frame->sample; }
    else { high = guess; highSample = frame->sample; }
  }
  return place(low, lowSample);
}

std::string FlacIndex::HeaderFrom(const FramePlace& place) const {
  std::string info = info_;
  // How much is left. Windows' reader never returns from a file that says it has none, so one that
  // doesn't know its own length claims an hour.
  const uint64_t before = (uint64_t)std::llround(place.time * rate_);
  const uint64_t left = samples_ > before ? samples_ - before : (uint64_t)rate_ * 3600;
  info[13] = (char)(((uint8_t)info[13] & 0xF0) | (left >> 32 & 0x0F));
  for (int i = 0; i < 4; ++i) info[14 + i] = (char)(left >> (24 - 8 * i));
  std::fill(info.begin() + 18, info.end(), '\0'); // the checksum of the whole
  return std::string("fLaC") + std::string("\x80\0\0\x22", 4) + info;
}

// --- MP3 --------------------------------------------------------------------------------------------

std::optional<Mp3Index::Frame> Mp3Index::ParseFrame(const uint8_t* p, size_t size) {
  if (size < 4 || p[0] != 0xFF || (p[1] & 0xE0) != 0xE0) return std::nullopt;
  const int version = p[1] >> 3 & 3, layer = p[1] >> 1 & 3, bitrateCode = p[2] >> 4, rateCode = p[2] >> 2 & 3; // version: 3 is 1, 2 is 2, 0 is 2.5
  if (version == 1 || layer != 1 || bitrateCode == 0 || bitrateCode == 15 || rateCode == 3 || (p[3] & 3) == 2) return std::nullopt;
  static constexpr int kFirst[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
  static constexpr int kSecond[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
  static constexpr int kRates[] = {44'100, 48'000, 32'000};
  Frame f;
  const bool first = version == 3;
  f.bitrate = (first ? kFirst : kSecond)[bitrateCode] * 1000;
  f.rate = kRates[rateCode] >> (first ? 0 : version == 2 ? 1 : 2);
  f.samples = first ? 1152 : 576;
  f.channels = p[3] >> 6 == 3 ? 1 : 2;
  f.bytes = f.samples / 8 * f.bitrate / f.rate + (p[2] >> 1 & 1);
  f.side = first ? (f.channels == 1 ? 17 : 32) : (f.channels == 1 ? 9 : 17);
  return f;
}

std::optional<Mp3Index> Mp3Index::Open(SongStream& stream, uint64_t at) {
  Bytes data;
  if (!ReadBytes(stream, at, 64 * 1024, data)) return std::nullopt;
  // Two frames in a row, so that bytes which only look like one don't count.
  size_t i = 0;
  std::optional<Frame> frame;
  for (; i + 4 < data.size(); ++i) {
    frame = ParseFrame(&data[i], data.size() - i);
    if (!frame) continue;
    const size_t next = i + frame->bytes;
    if (next + 4 > data.size()) { if (i == 0) break; frame.reset(); continue; }
    const auto second = ParseFrame(&data[next], data.size() - next);
    if (second && second->rate == frame->rate && second->samples == frame->samples) break;
    frame.reset();
  }
  if (!frame) return std::nullopt;
  Mp3Index index;
  index.first_ = *frame;
  index.start_ = at + i;
  // The first frame may hold no sound but facts about the rest.
  const size_t facts = i + 4 + frame->side;
  std::optional<uint64_t> frames, bytes;
  if (facts + 120 <= data.size() && (std::memcmp(&data[facts], "Xing", 4) == 0 || std::memcmp(&data[facts], "Info", 4) == 0)) {
    index.constant_ = data[facts] == 'I';
    const uint32_t flags = (uint32_t)Big(&data[facts + 4], 4);
    size_t p = facts + 8;
    if (flags & 1) { frames = Big(&data[p], 4); p += 4; }
    if (flags & 2) { bytes = Big(&data[p], 4); p += 4; }
    if ((flags & 4) && p + 100 <= data.size()) index.contents_.assign(&data[p], &data[p] + 100);
    index.start_ += frame->bytes;
  } else if (i + 36 + 26 <= data.size() && std::memcmp(&data[i + 36], "VBRI", 4) == 0) {
    index.constant_ = false;
    bytes = Big(&data[i + 36 + 10], 4);
    frames = Big(&data[i + 36 + 14], 4);
    index.start_ += frame->bytes;
  }
  if (const auto length = stream.Length(); length && *length > index.start_) index.length_ = *length - index.start_;
  else if (bytes && *bytes) index.length_ = bytes;
  index.frameBytes_ = (double)frame->samples / 8 * frame->bitrate / frame->rate;
  if (frames && *frames) index.duration_ = (double)*frames * frame->samples / frame->rate;
  else if (index.length_ && index.constant_) index.duration_ = (double)*index.length_ * 8 / frame->bitrate;
  index.countedTo_ = index.start_;
  return index;
}

std::optional<uint64_t> Mp3Index::Resync(SongStream& stream, uint64_t at) const {
  Bytes data;
  if (!ReadBytes(stream, at, 8 * 1024, data)) return std::nullopt;
  for (size_t i = 0; i + 4 < data.size(); ++i) {
    const auto frame = ParseFrame(&data[i], data.size() - i);
    if (!frame || frame->rate != first_.rate || frame->samples != first_.samples) continue;
    const size_t next = i + frame->bytes;
    if (next + 4 > data.size()) return at + i;
    const auto second = ParseFrame(&data[next], data.size() - next);
    if (second && second->rate == first_.rate && second->samples == first_.samples) return at + i;
  }
  return at; // the end, most likely
}

std::optional<FramePlace> Mp3Index::Find(SongStream& stream, double seconds) {
  const double frameSeconds = (double)first_.samples / first_.rate;
  // A frame can borrow from the ones before it, so decoding starts a few early.
  const double wanted = seconds - 10 * frameSeconds;
  if (wanted <= 0) return FramePlace{start_, 0};
  const uint64_t frame = (uint64_t)(wanted / frameSeconds);
  if (constant_) {
    const auto at = Resync(stream, start_ + (uint64_t)std::ceil((double)frame * frameBytes_ - 1));
    if (!at) return std::nullopt;
    return FramePlace{*at, std::round((double)(*at - start_) / frameBytes_) * frameSeconds};
  }
  // Count on through whatever has arrived.
  uint8_t header[4];
  while (countedFrames_ <= frame + 32 && stream.Peek(countedTo_, reinterpret_cast<char*>(header), 4)) {
    const auto f = ParseFrame(header, 4);
    if (!f) break;
    if (countedFrames_ % 32 == 0) counted_.push_back(countedTo_);
    ++countedFrames_;
    countedTo_ += f->bytes;
  }
  if (frame / 32 < counted_.size()) return FramePlace{counted_[(size_t)(frame / 32)], (double)(frame / 32 * 32) * frameSeconds};
  if (!length_ || duration_ <= 0) return FramePlace{counted_.empty() ? start_ : counted_.back(), counted_.empty() ? 0 : (double)(counted_.size() - 1) * 32 * frameSeconds};
  const double percent = std::clamp(wanted / duration_ * 100, 0.0, 99.99);
  double part = percent / 100;
  if (contents_.size() == 100) {
    const double low = contents_[(size_t)percent], high = percent >= 99 ? 256 : contents_[(size_t)percent + 1];
    part = (low + (high - low) * (percent - std::floor(percent))) / 256;
  }
  const auto at = Resync(stream, start_ + (uint64_t)(part * (double)*length_));
  if (!at) return std::nullopt;
  return FramePlace{*at, wanted};
}

// --- Media Foundation -------------------------------------------------------------------------------

namespace {

// A SongStream as Media Foundation reads one: some bytes of our own, then the file from a point on.
class ByteStream : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFByteStream, IMFAttributes, FtmBase> {
public:
  ByteStream(std::shared_ptr<SongStream> stream, std::string prefix, uint64_t from, bool frames, const std::string& type)
      : stream_(std::move(stream)), prefix_(std::move(prefix)), from_(from), frames_(frames) {
    MFCreateAttributes(&attributes_, 1);
    // What the server calls it is only a hint: Media Foundation looks at the bytes too.
    const std::string plain = type.substr(0, type.find(';'));
    if (attributes_ && !plain.empty()) attributes_->SetString(MF_BYTESTREAM_CONTENT_TYPE, Widen(plain).c_str());
  }
  void Opened() { opening_ = false; }
  bool Failed() const { return failed_; } // a read didn't arrive, which a reader doesn't recover from

  STDMETHODIMP GetCapabilities(DWORD* caps) override {
    *caps = MFBYTESTREAM_IS_READABLE | MFBYTESTREAM_IS_SEEKABLE | MFBYTESTREAM_IS_REMOTE | MFBYTESTREAM_HAS_SLOW_SEEK;
    return S_OK;
  }
  STDMETHODIMP GetLength(QWORD* length) override { *length = Length(); return S_OK; }
  STDMETHODIMP SetLength(QWORD) override { return E_NOTIMPL; }
  STDMETHODIMP GetCurrentPosition(QWORD* at) override { std::lock_guard lock(mutex_); *at = at_; return S_OK; }
  STDMETHODIMP SetCurrentPosition(QWORD at) override { std::lock_guard lock(mutex_); at_ = at; return S_OK; }
  STDMETHODIMP IsEndOfStream(BOOL* end) override { std::lock_guard lock(mutex_); *end = at_ >= Length(); return S_OK; }
  STDMETHODIMP Seek(MFBYTESTREAM_SEEK_ORIGIN origin, LONGLONG offset, DWORD, QWORD* at) override {
    std::lock_guard lock(mutex_);
    at_ = (QWORD)(origin == msoCurrent ? (LONGLONG)at_ + offset : offset);
    if (at) *at = at_;
    return S_OK;
  }

  STDMETHODIMP Read(BYTE* out, ULONG size, ULONG* got) override {
    struct Wait { std::mutex m; std::condition_variable ready; bool done = false; HRESULT hr = S_OK; ULONG n = 0; } wait;
    Start(out, size, [&](HRESULT hr, ULONG n) { std::lock_guard lock(wait.m); wait.hr = hr; wait.n = n; wait.done = true; wait.ready.notify_one(); });
    std::unique_lock lock(wait.m);
    wait.ready.wait(lock, [&] { return wait.done; });
    if (got) *got = wait.n;
    return wait.hr;
  }

  struct Count : RuntimeClass<RuntimeClassFlags<ClassicCom>, IUnknown> { std::atomic<ULONG> n{0}; };

  STDMETHODIMP BeginRead(BYTE* out, ULONG size, IMFAsyncCallback* callback, IUnknown* state) override {
    const auto count = Make<Count>();
    ComPtr<IMFAsyncResult> result;
    if (const HRESULT hr = MFCreateAsyncResult(count.Get(), callback, state, &result); FAILED(hr)) return hr;
    Start(out, size, [count, result](HRESULT hr, ULONG n) {
      count->n = n;
      result->SetStatus(hr);
      MFInvokeCallback(result.Get());
    });
    return S_OK;
  }
  STDMETHODIMP EndRead(IMFAsyncResult* result, ULONG* got) override {
    ComPtr<IUnknown> count;
    if (FAILED(result->GetObject(&count))) return E_INVALIDARG;
    *got = static_cast<Count*>(count.Get())->n;
    return result->GetStatus();
  }
  STDMETHODIMP Write(const BYTE*, ULONG, ULONG*) override { return E_NOTIMPL; }
  STDMETHODIMP BeginWrite(const BYTE*, ULONG, IMFAsyncCallback*, IUnknown*) override { return E_NOTIMPL; }
  STDMETHODIMP EndWrite(IMFAsyncResult*, ULONG*) override { return E_NOTIMPL; }
  STDMETHODIMP Flush() override { return S_OK; }
  STDMETHODIMP Close() override { return S_OK; }

  // IMFAttributes, which Media Foundation asks the content type of: all passed on.
  STDMETHODIMP GetItem(REFGUID k, PROPVARIANT* v) override { return attributes_->GetItem(k, v); }
  STDMETHODIMP GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { return attributes_->GetItemType(k, t); }
  STDMETHODIMP CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r) override { return attributes_->CompareItem(k, v, r); }
  STDMETHODIMP Compare(IMFAttributes* a, MF_ATTRIBUTES_MATCH_TYPE t, BOOL* r) override { return attributes_->Compare(a, t, r); }
  STDMETHODIMP GetUINT32(REFGUID k, UINT32* v) override { return attributes_->GetUINT32(k, v); }
  STDMETHODIMP GetUINT64(REFGUID k, UINT64* v) override { return attributes_->GetUINT64(k, v); }
  STDMETHODIMP GetDouble(REFGUID k, double* v) override { return attributes_->GetDouble(k, v); }
  STDMETHODIMP GetGUID(REFGUID k, GUID* v) override { return attributes_->GetGUID(k, v); }
  STDMETHODIMP GetStringLength(REFGUID k, UINT32* n) override { return attributes_->GetStringLength(k, n); }
  STDMETHODIMP GetString(REFGUID k, LPWSTR v, UINT32 size, UINT32* n) override { return attributes_->GetString(k, v, size, n); }
  STDMETHODIMP GetAllocatedString(REFGUID k, LPWSTR* v, UINT32* n) override { return attributes_->GetAllocatedString(k, v, n); }
  STDMETHODIMP GetBlobSize(REFGUID k, UINT32* n) override { return attributes_->GetBlobSize(k, n); }
  STDMETHODIMP GetBlob(REFGUID k, UINT8* v, UINT32 size, UINT32* n) override { return attributes_->GetBlob(k, v, size, n); }
  STDMETHODIMP GetAllocatedBlob(REFGUID k, UINT8** v, UINT32* n) override { return attributes_->GetAllocatedBlob(k, v, n); }
  STDMETHODIMP GetUnknown(REFGUID k, REFIID i, LPVOID* v) override { return attributes_->GetUnknown(k, i, v); }
  STDMETHODIMP SetItem(REFGUID k, REFPROPVARIANT v) override { return attributes_->SetItem(k, v); }
  STDMETHODIMP DeleteItem(REFGUID k) override { return attributes_->DeleteItem(k); }
  STDMETHODIMP DeleteAllItems() override { return attributes_->DeleteAllItems(); }
  STDMETHODIMP SetUINT32(REFGUID k, UINT32 v) override { return attributes_->SetUINT32(k, v); }
  STDMETHODIMP SetUINT64(REFGUID k, UINT64 v) override { return attributes_->SetUINT64(k, v); }
  STDMETHODIMP SetDouble(REFGUID k, double v) override { return attributes_->SetDouble(k, v); }
  STDMETHODIMP SetGUID(REFGUID k, REFGUID v) override { return attributes_->SetGUID(k, v); }
  STDMETHODIMP SetString(REFGUID k, LPCWSTR v) override { return attributes_->SetString(k, v); }
  STDMETHODIMP SetBlob(REFGUID k, const UINT8* v, UINT32 n) override { return attributes_->SetBlob(k, v, n); }
  STDMETHODIMP SetUnknown(REFGUID k, IUnknown* v) override { return attributes_->SetUnknown(k, v); }
  STDMETHODIMP LockStore() override { return attributes_->LockStore(); }
  STDMETHODIMP UnlockStore() override { return attributes_->UnlockStore(); }
  STDMETHODIMP GetCount(UINT32* n) override { return attributes_->GetCount(n); }
  STDMETHODIMP GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override { return attributes_->GetItemByIndex(i, k, v); }
  STDMETHODIMP CopyAllItems(IMFAttributes* to) override { return attributes_->CopyAllItems(to); }

private:
  uint64_t Length() const {
    const auto length = stream_->Length();
    // A server that doesn't say: longer than any song, and the end is found when it comes.
    return prefix_.size() + (!length ? uint64_t(1) << 32 : *length > from_ ? *length - from_ : 0);
  }

  void Start(BYTE* out, ULONG size, std::function<void(HRESULT, ULONG)> done) {
    uint64_t at;
    ULONG here = 0; // answered without the file
    {
      std::lock_guard lock(mutex_);
      at = at_;
      if (at < prefix_.size()) {
        here = (ULONG)std::min<uint64_t>(size, prefix_.size() - at);
        std::memcpy(out, prefix_.data() + at, here);
      } else if (opening_ && frames_ && at > reached_ && (at > reached_ + 256 * 1024 || (size <= 1024 && at + size >= Length()))) {
        // Windows looks for a tag at the very end of an MP3 before playing any of it. There is nothing
        // there that som needs, and a server still converting the song hasn't got that far.
        const uint64_t length = Length();
        here = at >= length ? 0 : (ULONG)std::min<uint64_t>(size, length - at);
        std::memset(out, 0, here);
        size = here;
      }
      at_ = at + here;
    }
    // A short read is taken for the end of the file, so what follows the prefix has to come too.
    if (here == size) done(S_OK, here);
    else Fill(out + here, size - here, at + here - prefix_.size(), here, std::move(done));
  }

  // Reads all of it, however many pieces it comes in.
  void Fill(BYTE* out, ULONG size, uint64_t at, ULONG before, std::function<void(HRESULT, ULONG)> done) {
    const ComPtr<ByteStream> self(this);
    stream_->ReadSoon(from_ + at, reinterpret_cast<char*>(out), size, [=, this, done = std::move(done)](SongStream::Status status, size_t n) mutable {
      (void)self;
      if (status == SongStream::Status::Ok && n > 0 && n < size) return Fill(out + n, size - (ULONG)n, at + n, before + (ULONG)n, std::move(done));
      const ULONG total = before + (ULONG)n;
      if (status != SongStream::Status::Ok) failed_ = true;
      // Where the next read carries on, unless it was moved meanwhile.
      if (status == SongStream::Status::Ok) Moved(at + n);
      done(status == SongStream::Status::Ok ? S_OK : E_ABORT, status == SongStream::Status::Ok ? total : 0);
    });
  }
  void Moved(uint64_t to) {
    std::lock_guard lock(mutex_);
    at_ = prefix_.size() + to;
    reached_ = std::max(reached_, at_);
  }

  const std::shared_ptr<SongStream> stream_;
  const std::string prefix_;
  const uint64_t from_;
  const bool frames_;
  ComPtr<IMFAttributes> attributes_;
  std::mutex mutex_;
  uint64_t at_ = 0, reached_ = 0;
  std::atomic<bool> opening_{true}, failed_{false};
};

struct MediaFoundation {
  const HRESULT started = MFStartup(MF_VERSION, MFSTARTUP_LITE);
  ~MediaFoundation() { if (SUCCEEDED(started)) MFShutdown(); }
};

// Media Foundation's reader over one ByteStream.
struct Reader {
  ComPtr<ByteStream> bytes;
  ComPtr<IMFMediaSource> source;
  ComPtr<IMFSourceReader> reader;
  AudioFormat format;
  int bits = 32;
  bool floats = true;

  ~Reader() { reader.Reset(); if (source) source->Shutdown(); }

  bool Open(std::shared_ptr<SongStream> stream, std::string prefix, uint64_t from, bool frames, const std::string& type) {
    bytes = Make<ByteStream>(std::move(stream), std::move(prefix), from, frames, type);
    ComPtr<IMFSourceResolver> resolver;
    ComPtr<IUnknown> object;
    MF_OBJECT_TYPE kind = MF_OBJECT_INVALID;
    if (FAILED(MFCreateSourceResolver(&resolver)) ||
        FAILED(resolver->CreateObjectFromByteStream(bytes.Get(), nullptr,
                                                    MF_RESOLUTION_MEDIASOURCE | MF_RESOLUTION_READ | MF_RESOLUTION_CONTENT_DOES_NOT_HAVE_TO_MATCH_EXTENSION_OR_MIME_TYPE,
                                                    nullptr, &kind, &object)) ||
        FAILED(object.As(&source)) || FAILED(MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, &reader)) ||
        FAILED(reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE)) ||
        FAILED(reader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE)))
      return false;
    ComPtr<IMFMediaType> wanted;
    if (FAILED(MFCreateMediaType(&wanted))) return false;
    wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    wanted->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    if (FAILED(reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, wanted.Get()))) {
      wanted->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
      if (FAILED(reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, wanted.Get()))) return false;
    }
    return ReadFormat();
  }

  bool ReadFormat() {
    ComPtr<IMFMediaType> type;
    UINT32 rate = 0, channels = 0, depth = 0;
    GUID subtype{};
    if (FAILED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &type)) || FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) ||
        FAILED(type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) || FAILED(type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels)) ||
        FAILED(type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &depth)) || !rate || !channels || channels > 8)
      return false;
    floats = subtype == MFAudioFormat_Float;
    bits = (int)depth;
    if (floats ? bits != 32 : bits != 16 && bits != 24 && bits != 32) return false;
    format = {(int)rate, (int)channels, MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_CHANNEL_MASK, 0)};
    return true;
  }

  double Duration() const {
    PROPVARIANT value;
    PropVariantInit(&value);
    double seconds = 0;
    if (SUCCEEDED(reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &value)) && value.vt == VT_UI8)
      seconds = (double)value.uhVal.QuadPart / 1e7;
    PropVariantClear(&value);
    return seconds;
  }

  bool Seek(double seconds) {
    PROPVARIANT value;
    PropVariantInit(&value);
    value.vt = VT_I8;
    value.hVal.QuadPart = (LONGLONG)(seconds * 1e7);
    return SUCCEEDED(reader->SetCurrentPosition(GUID_NULL, value));
  }

  AudioTrack::Got Next(AudioChunk& out) {
    for (int empty = 0; empty < 1000; ++empty) {
      DWORD flags = 0;
      LONGLONG time = 0;
      ComPtr<IMFSample> sample;
      if (FAILED(reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, &time, &sample)) ||
          (flags & MF_SOURCE_READERF_ERROR)) return AudioTrack::Got::Failed;
      bytes->Opened();
      if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) && !ReadFormat()) return AudioTrack::Got::Failed;
      if (sample) {
        ComPtr<IMFMediaBuffer> buffer;
        BYTE* data = nullptr;
        DWORD size = 0;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->Lock(&data, nullptr, &size))) return AudioTrack::Got::Failed;
        out.format = format;
        out.time = (double)time / 1e7;
        const size_t count = size / (bits / 8) / format.channels * format.channels;
        out.samples.resize(count);
        if (floats) std::memcpy(out.samples.data(), data, count * 4);
        else for (size_t i = 0; i < count; ++i) {
          const BYTE* p = data + i * (bits / 8);
          const int32_t v = bits == 16 ? (int32_t)((uint32_t)p[0] << 16 | (uint32_t)p[1] << 24)
                          : bits == 24 ? (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24)
                                       : (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
          out.samples[i] = (float)v / 2147483648.0f;
        }
        buffer->Unlock();
        if (count) return AudioTrack::Got::Chunk;
      }
      if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return AudioTrack::Got::End;
    }
    return AudioTrack::Got::Failed;
  }
};

class Track : public AudioTrack {
public:
  explicit Track(std::shared_ptr<SongStream> stream) : stream_(std::move(stream)) {}

  bool Start() {
    Bytes head;
    if (stream_->WaitUntilOpen() != SongStream::Status::Ok || !ReadBytes(*stream_, 0, 16, head)) return false;
    type_ = stream_->Type();
    const uint64_t tag = TagSize(head);
    if (tag && (!ReadBytes(*stream_, tag, 16, head))) return false;
    if (head.size() >= 4 && std::memcmp(head.data(), "fLaC", 4) == 0) flac_ = FlacIndex::Open(*stream_, tag);
    else if (tag || (head.size() >= 2 && head[0] == 0xFF && (head[1] & 0xE6) == 0xE2)) mp3_ = Mp3Index::Open(*stream_, tag);
    return OpenFrom(0);
  }

  double Duration() const override { return flac_ ? flac_->Duration() : mp3_ ? mp3_->Duration() : duration_; }

  bool Seek(double seconds) override {
    seconds = std::max(0.0, seconds);
    skipTo_ = seconds;
    if (flac_ || mp3_) return OpenFrom(seconds);
    if (!reader_ || reader_->bytes->Failed()) { if (!OpenFrom(0)) return false; }
    if (duration_ > 0 && seconds >= duration_) { over_ = true; return true; }
    over_ = false;
    return reader_->Seek(seconds);
  }

  Got Read(AudioChunk& out) override {
    if (over_) return Got::End;
    if (!reader_) return Got::Failed;
    for (;;) {
      const Got got = reader_->Next(out);
      if (got != Got::Chunk) return got;
      out.time += base_;
      // From the exact moment asked for, not the start of whatever it is part of.
      if (out.time >= skipTo_) return Got::Chunk;
      const int frames = out.Frames(), drop = (int)std::min<double>(frames, std::round((skipTo_ - out.time) * out.format.rate));
      if (drop >= frames) continue;
      out.samples.erase(out.samples.begin(), out.samples.begin() + (size_t)drop * out.format.channels);
      out.time += (double)drop / out.format.rate;
      return Got::Chunk;
    }
  }

private:
  bool OpenFrom(double seconds) {
    over_ = false;
    reader_.reset();
    std::string prefix;
    FramePlace place;
    if (flac_ || mp3_) {
      const auto found = flac_ ? flac_->Find(*stream_, seconds) : mp3_->Find(*stream_, seconds);
      if (!found) return false;
      place = *found;
      if (flac_) prefix = flac_->HeaderFrom(place);
      if (const double all = Duration(); all > 0 && seconds >= all) { over_ = true; return true; }
    }
    base_ = place.time;
    auto reader = std::make_unique<Reader>();
    const std::string type = flac_ ? "audio/flac" : mp3_ ? "audio/mpeg" : type_;
    if (!reader->Open(stream_, std::move(prefix), place.at, mp3_.has_value(), type)) return false;
    reader_ = std::move(reader);
    if (!flac_ && !mp3_) duration_ = reader_->Duration();
    return true;
  }

  const std::shared_ptr<SongStream> stream_;
  std::string type_;
  std::optional<FlacIndex> flac_;
  std::optional<Mp3Index> mp3_;
  MediaFoundation started_;
  std::unique_ptr<Reader> reader_;
  double base_ = 0, skipTo_ = 0, duration_ = 0;
  bool over_ = false;
};

} // namespace

bool AudioTrack::Available() {
  static const bool available = [] {
    const DWORD flags = LOAD_LIBRARY_SEARCH_SYSTEM32;
    return LoadLibraryExW(L"mfplat.dll", nullptr, flags) && LoadLibraryExW(L"mfreadwrite.dll", nullptr, flags);
  }();
  return available;
}

std::unique_ptr<AudioTrack> AudioTrack::Open(std::shared_ptr<SongStream> stream) {
  if (!Available()) return nullptr;
  auto track = std::make_unique<Track>(std::move(stream));
  return track->Start() ? std::move(track) : nullptr;
}

} // namespace som
