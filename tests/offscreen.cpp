#include "offscreen.h"
#include <windows.h>
#include <wincodec.h>
#include <stdexcept>
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "type.h"

namespace offscreen {

using som::gpu::ComPtr;

Screen::Screen(int width, int height, float s) : scale(s) {
  (void)CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
  if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1, D3D11_SDK_VERSION, &device, nullptr, &context)))
    throw std::runtime_error("no Direct3D");
  som::gpu::Init(device.Get(), context.Get());
  som::type::Init(SOM_TEST_FONTS);
  target_ = som::gpu::MakeTexture(width, height, DXGI_FORMAT_R8G8B8A8_UNORM, som::gpu::Draw);
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {(float)width, (float)height};
  io.DeltaTime = 1.0f / 60;
  ImGui_ImplDX11_Init(device.Get(), context.Get());
}

Screen::~Screen() {
  ImGui_ImplDX11_Shutdown();
  ImGui::DestroyContext();
  som::type::Shutdown();
  som::gpu::Shutdown();
}

void Screen::Frame(const std::function<void()>& build, ImU32 clear, bool draw) {
  time += 1.0 / 60;
  som::type::BeginFrame();
  ImGui_ImplDX11_NewFrame();
  ImGui::NewFrame();
  build();
  ImGui::Render();
  if (!draw) return;
  const ImVec4 page = ImGui::ColorConvertU32ToFloat4(clear);
  ID3D11DeviceContext* context = som::gpu::Context();
  context->OMSetRenderTargets(1, target_.target.GetAddressOf(), nullptr);
  context->ClearRenderTargetView(target_.target.Get(), &page.x);
  ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

Picture Screen::Read(const som::gpu::Texture& texture) {
  D3D11_TEXTURE2D_DESC desc;
  texture.texture->GetDesc(&desc);
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  ComPtr<ID3D11Texture2D> copy;
  som::gpu::Device()->CreateTexture2D(&desc, nullptr, &copy);
  som::gpu::Context()->CopyResource(copy.Get(), texture.texture.Get());
  D3D11_MAPPED_SUBRESOURCE mapped;
  Picture out{(int)desc.Width, (int)desc.Height, {}};
  if (FAILED(som::gpu::Context()->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return out;
  for (int y = 0; y < out.height; ++y)
    for (int x = 0; x < out.width; ++x) {
      const uint8_t* p = (const uint8_t*)mapped.pData + (size_t)y * mapped.RowPitch + (size_t)x * 4;
      out.pixels.push_back({p[0], p[1], p[2]});
    }
  som::gpu::Context()->Unmap(copy.Get(), 0);
  return out;
}

void Picture::Save(const std::wstring& path) const {
  std::vector<uint8_t> bytes;
  for (const Pixel& p : pixels) bytes.insert(bytes.end(), {(uint8_t)p.b, (uint8_t)p.g, (uint8_t)p.r});
  ComPtr<IWICImagingFactory> wic;
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapEncoder> encoder;
  ComPtr<IWICBitmapFrameEncode> frame;
  CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
  wic->CreateStream(&stream);
  if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) throw std::runtime_error("couldn't write the picture");
  wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
  encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
  encoder->CreateNewFrame(&frame, nullptr);
  frame->Initialize(nullptr);
  frame->SetSize((UINT)width, (UINT)height);
  WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
  frame->SetPixelFormat(&format);
  frame->WritePixels((UINT)height, (UINT)width * 3, (UINT)bytes.size(), bytes.data());
  frame->Commit();
  encoder->Commit();
}

} // namespace offscreen
