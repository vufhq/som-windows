#include "picture.h"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace som {
namespace {

// Windows' picture decoder is a COM component, so the thread using it has to have COM running.
struct Com {
  const HRESULT started = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ~Com() { if (SUCCEEDED(started)) CoUninitialize(); }
};

constexpr UINT kLargest = 16'384; // no cover is this big; a broken file might claim to be

} // namespace

std::optional<Picture> Picture::Decode(const std::string& bytes, int maxSide) {
  if (bytes.empty() || bytes.size() > MAXDWORD) return std::nullopt;
  const Com com;
  ComPtr<IWICImagingFactory> factory;
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapDecoder> decoder;
  ComPtr<IWICBitmapFrameDecode> frame;
  ComPtr<IWICFormatConverter> converted;
  UINT w = 0, h = 0;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
      FAILED(factory->CreateStream(&stream)) ||
      FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(bytes.data())), (DWORD)bytes.size())) ||
      FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
      FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h || w > kLargest || h > kLargest)
    return std::nullopt;
  ComPtr<IWICBitmapSource> source = frame;
  const UINT side = std::min(w, h);
  if (w != h) {
    ComPtr<IWICBitmapClipper> middle;
    const WICRect square{(INT)(w - side) / 2, (INT)(h - side) / 2, (INT)side, (INT)side};
    if (FAILED(factory->CreateBitmapClipper(&middle)) || FAILED(middle->Initialize(source.Get(), &square))) return std::nullopt;
    source = middle;
  }
  const UINT to = std::min(side, (UINT)std::max(1, maxSide));
  if (to != side) {
    ComPtr<IWICBitmapScaler> scaled;
    if (FAILED(factory->CreateBitmapScaler(&scaled)) || FAILED(scaled->Initialize(source.Get(), to, to, WICBitmapInterpolationModeFant))) return std::nullopt;
    source = scaled;
  }
  // Last, because the scaler may hand back another order of colours than it was given.
  if (FAILED(factory->CreateFormatConverter(&converted)) ||
      FAILED(converted->Initialize(source.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
    return std::nullopt;
  Picture out;
  out.width = out.height = (int)to;
  out.rgba.resize((size_t)to * to * 4);
  if (FAILED(converted->CopyPixels(nullptr, to * 4, (UINT)out.rgba.size(), out.rgba.data()))) return std::nullopt;
  return out;
}

} // namespace som
