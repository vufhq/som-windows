#include "smoke.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>
#include "shaders/smoke_advect.h"
#include "shaders/smoke_colour.h"
#include "shaders/smoke_divergence.h"
#include "shaders/smoke_pressure.h"
#include "shaders/smoke_project.h"
#include "shaders/smoke_resample.h"

namespace som {
namespace {

constexpr float kDt = 0.008f, kForce = 8, kReach = 0.17f; // the push, and how far it reaches as a share of the shorter side
constexpr int kPressureSteps = 8;

struct Shaders {
  gpu::ComPtr<ID3D11ComputeShader> advect, divergence, pressure, project, resample;
  gpu::ComPtr<ID3D11PixelShader> colour;
  gpu::ComPtr<ID3D11SamplerState> linear;
  ID3D11Device* device = nullptr;
};

const Shaders& Compiled() {
  static Shaders s;
  ID3D11Device* device = gpu::Device();
  if (s.device == device) return s;
  s = {};
  s.device = device;
  device->CreateComputeShader(k_smoke_advect, sizeof k_smoke_advect, nullptr, &s.advect);
  device->CreateComputeShader(k_smoke_divergence, sizeof k_smoke_divergence, nullptr, &s.divergence);
  device->CreateComputeShader(k_smoke_pressure, sizeof k_smoke_pressure, nullptr, &s.pressure);
  device->CreateComputeShader(k_smoke_project, sizeof k_smoke_project, nullptr, &s.project);
  device->CreateComputeShader(k_smoke_resample, sizeof k_smoke_resample, nullptr, &s.resample);
  device->CreatePixelShader(k_smoke_colour, sizeof k_smoke_colour, nullptr, &s.colour);
  D3D11_SAMPLER_DESC sampler{};
  sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
  sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
  sampler.MaxLOD = D3D11_FLOAT32_MAX;
  device->CreateSamplerState(&sampler, &s.linear);
  return s;
}

void Dispatch(ID3D11ComputeShader* shader, std::initializer_list<const gpu::Texture*> in, const gpu::Texture& out) {
  ID3D11DeviceContext* c = gpu::Context();
  ID3D11ShaderResourceView* views[2] = {};
  UINT count = 0;
  for (const gpu::Texture* t : in) views[count++] = t->view.Get();
  c->CSSetShader(shader, nullptr, 0);
  c->CSSetShaderResources(0, 2, views);
  c->CSSetUnorderedAccessViews(0, 1, out.write.GetAddressOf(), nullptr);
  c->Dispatch((UINT)(out.width + 15) / 16, (UINT)(out.height + 15) / 16, 1);
  // Let go of both, as what was written is read next.
  ID3D11ShaderResourceView* noViews[2] = {};
  ID3D11UnorderedAccessView* noWrite = nullptr;
  c->CSSetShaderResources(0, 2, noViews);
  c->CSSetUnorderedAccessViews(0, 1, &noWrite, nullptr);
}

} // namespace

Stirrer::Move Stirrer::Step(float seconds) {
  const ImVec2 to(target_.x - position_.x, target_.y - position_.y);
  const float distance = std::sqrt(to.x * to.x + to.y * to.y);
  if (distance < 0.02f) {
    PickTarget();
    return {position_, {0, 0}};
  }
  const float share = std::min(kSpeed * seconds, distance) / distance;
  const ImVec2 movement(to.x * share, to.y * share);
  position_ = {position_.x + movement.x, position_.y + movement.y};
  return {position_, movement};
}

void Stirrer::PickTarget() {
  target_ = {std::uniform_real_distribution<float>(-0.8f, 0.8f)(random_), std::uniform_real_distribution<float>(-0.85f, 0.3f)(random_)};
}

Smoke::Palette Smoke::Palette::Around(Vec3 a, Vec3 background) {
  const auto times = [&](float k) { return Vec3{a.x * k, a.y * k, a.z * k}; };
  return {{{}, times(0.18f), times(0.6f), a, {a.x + (1 - a.x) * 0.45f, a.y + (1 - a.y) * 0.45f, a.z + (1 - a.z) * 0.45f}}, background};
}

void Smoke::Resize(float width, float height) {
  const int w = std::max(8, (int)std::round(width * kCellsPerPoint)), h = std::max(8, (int)std::round(height * kCellsPerPoint));
  if (grid_.width == w && grid_.height == h) return;
  Grid next{w, h};
  next.velocity = gpu::MakeTexture(w, h, DXGI_FORMAT_R16G16_FLOAT, gpu::Write);
  next.velocityNext = gpu::MakeTexture(w, h, DXGI_FORMAT_R16G16_FLOAT, gpu::Write);
  next.divergence = gpu::MakeTexture(w, h, DXGI_FORMAT_R16_FLOAT, gpu::Write);
  next.pressure = gpu::MakeTexture(w, h, DXGI_FORMAT_R16_FLOAT, gpu::Write);
  next.pressureNext = gpu::MakeTexture(w, h, DXGI_FORMAT_R16_FLOAT, gpu::Write);
  for (const gpu::Texture* t : {&next.velocity, &next.velocityNext, &next.divergence, &next.pressure, &next.pressureNext})
    if (!t->write) return;
  if (grid_.width) {
    gpu::Context()->CSSetSamplers(0, 1, Compiled().linear.GetAddressOf());
    Dispatch(Compiled().resample.Get(), {&grid_.velocity}, next.velocity);
  }
  grid_ = std::move(next);
}

int Smoke::Steps(double seconds) {
  owed_ = std::min(owed_ + std::max(0.0, seconds), 4 / kStepsPerSecond);
  const int due = (int)(owed_ * kStepsPerSecond + 1e-9); // a hair, so sixtieths that add up to one count as one
  owed_ = std::max(0.0, owed_ - due / kStepsPerSecond);
  return due;
}

void Smoke::Run(int count) {
  if (!grid_.width || count <= 0) return;
  const Shaders& s = Compiled();
  ID3D11DeviceContext* c = gpu::Context();
  c->CSSetSamplers(0, 1, s.linear.GetAddressOf());
  const float w = (float)grid_.width, h = (float)grid_.height;
  for (int i = 0; i < count; ++i) {
    // The push reaches the same distance across and down, in cells, and its centre stays far enough in
    // that it never meets the still border.
    const float radius = std::max(4.0f, kReach * std::min(w, h));
    const ImVec2 px(1 / w, 1 / h), reach(2 * radius * px.x, 2 * radius * px.y);
    const Stirrer::Move move = stirrer_.Step(1 / (float)kStepsPerSecond);
    const ImVec2 limit(std::max(0.0f, 1 - reach.x - 2 * px.x), std::max(0.0f, 1 - reach.y - 2 * px.y));
    const float push = Stirrer::kBoost / 2 * kForce;
    const struct { ImVec2 px, ratio, force, center, reach; float dt, pad; } step{
        px, {std::max(w, h) / w, std::max(w, h) / h}, {move.movement.x * push, move.movement.y * push},
        {std::clamp(move.position.x, -limit.x, limit.x), std::clamp(move.position.y, -limit.y, limit.y)}, reach, kDt, 0};
    ID3D11Buffer* constants = step_.Set(step);
    c->CSSetConstantBuffers(0, 1, &constants);
    Dispatch(s.advect.Get(), {&grid_.velocity}, grid_.velocityNext);
    Dispatch(s.divergence.Get(), {&grid_.velocityNext}, grid_.divergence);
    for (int k = 0; k < kPressureSteps; ++k) {
      Dispatch(s.pressure.Get(), {&grid_.pressure, &grid_.divergence}, grid_.pressureNext);
      std::swap(grid_.pressure, grid_.pressureNext);
    }
    Dispatch(s.project.Get(), {&grid_.pressure, &grid_.velocityNext}, grid_.velocity);
    time_ += 1 / kStepsPerSecond;
  }
}

ID3D11Buffer* Smoke::Colours(float width, float height) {
  struct { float stops[5][4], background[4]; ImVec2 resolution; float time, strength, grain; unsigned seed; float fadeFrom, pad; } look{};
  for (int i = 0; i < 5; ++i) {
    const Vec3 v = palette.stops[i];
    const float stop[4] = {v.x, v.y, v.z, 1};
    std::copy(std::begin(stop), std::end(stop), look.stops[i]);
  }
  const float page[4] = {palette.background.x, palette.background.y, palette.background.z, 1};
  std::copy(std::begin(page), std::end(page), look.background);
  look.resolution = {width, height};
  look.time = (float)std::fmod(time_, 2000);
  look.strength = strength;
  look.grain = grain;
  look.seed = seed_;
  look.fadeFrom = fadeFrom;
  return colour_.Set(look);
}

void Smoke::DrawInto(const gpu::Texture& target) {
  ++seed_;
  gpu::DrawPassInto(target, Compiled().colour.Get(), Colours((float)target.width, (float)target.height), grid_.velocity.view.Get());
}

void Smoke::Draw(ImDrawList* dl, ImVec2 min, ImVec2 max, float scale, double now, bool still) {
  if (!Available() || max.x <= min.x || max.y <= min.y) return;
  Resize((max.x - min.x) / scale, (max.y - min.y) / scale);
  int steps = 0;
  if (!warm_) {
    steps = kWarmUpSteps; // even when it then holds still
    warm_ = true;
  } else if (!still) {
    steps = Steps(last_ < 0 ? 0 : now - last_);
  }
  last_ = now;
  Run(steps);
  if (!still) ++seed_;
  struct Shot { Smoke* smoke; ImVec2 min, max; } shot{this, min, max};
  dl->AddCallback([](const ImDrawList*, const ImDrawCmd* cmd) {
    const Shot& shot = *(const Shot*)cmd->UserCallbackData;
    const D3D11_VIEWPORT view{shot.min.x, shot.min.y, shot.max.x - shot.min.x, shot.max.y - shot.min.y, 0, 1};
    const D3D11_RECT clip{(LONG)cmd->ClipRect.x, (LONG)cmd->ClipRect.y, (LONG)cmd->ClipRect.z, (LONG)cmd->ClipRect.w};
    if (clip.right <= clip.left || clip.bottom <= clip.top || !shot.smoke->grid_.width) return;
    gpu::Context()->RSSetViewports(1, &view);
    gpu::Context()->RSSetScissorRects(1, &clip);
    gpu::DrawPass(Compiled().colour.Get(), shot.smoke->Colours(view.Width, view.Height), shot.smoke->grid_.velocity.view.Get());
  }, &shot, sizeof shot);
  dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState);
}

} // namespace som
