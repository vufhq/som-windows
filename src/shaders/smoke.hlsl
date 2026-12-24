// The smoke behind som's top-level pages: a small Navier-Stokes fluid (advection, pressure projection)
// stirred by a point that wanders on its own, coloured by how fast it moves. Every grid texture keeps a
// border of still cells. Translated from the Mac's FluidShaders.swift, kernel for kernel.
#include "screen.hlsli"

cbuffer Step : register(b0) {
  float2 px;     // one grid cell, in 0...1
  float2 ratio;  // longer side / each side, so motion is even on a tall or wide grid
  float2 force;  // the stirring point's push this step
  float2 center; // where it is, in -1...1
  float2 reach;  // how far its push reaches, in -1...1
  float dt;
};

bool IsEdge(uint2 cell, uint2 size) { return cell.x == 0 || cell.y == 0 || cell.x >= size.x - 1 || cell.y >= size.y - 1; }

// Carries the velocity along itself, then adds the stirring point's push.
Texture2D<float2> advectVelocity : register(t0);
RWTexture2D<float2> advectOut : register(u0);
[numthreads(16, 16, 1)] void smoke_advect(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  advectOut.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  if (IsEdge(id.xy, size)) { advectOut[id.xy] = 0; return; }
  float2 uv = (float2(id.xy) + 0.5) * px;
  float2 vel = advectVelocity.SampleLevel(linearClamp, uv, 0);
  float2 v = advectVelocity.SampleLevel(linearClamp, uv - vel * dt * ratio, 0);
  float2 circle = (uv * 2.0 - 1.0 - center) / reach;
  float d = 1.0 - min(length(circle), 1.0);
  advectOut[id.xy] = v + force * d * d;
}

Texture2D<float2> divergenceVelocity : register(t0);
RWTexture2D<float> divergenceOut : register(u0);
[numthreads(16, 16, 1)] void smoke_divergence(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  divergenceOut.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  if (IsEdge(id.xy, size)) { divergenceOut[id.xy] = 0; return; }
  float x0 = divergenceVelocity[id.xy - uint2(1, 0)].x;
  float x1 = divergenceVelocity[id.xy + uint2(1, 0)].x;
  float y0 = divergenceVelocity[id.xy - uint2(0, 1)].y;
  float y1 = divergenceVelocity[id.xy + uint2(0, 1)].y;
  divergenceOut[id.xy] = (x1 - x0 + y1 - y0) / 2.0 / dt;
}

// One Jacobi step towards the pressure that cancels the divergence.
Texture2D<float> pressureIn : register(t0);
Texture2D<float> pressureDivergence : register(t1);
RWTexture2D<float> pressureOut : register(u0);
[numthreads(16, 16, 1)] void smoke_pressure(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  pressureOut.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  if (IsEdge(id.xy, size)) { pressureOut[id.xy] = 0; return; }
  float p0 = pressureIn[id.xy + uint2(1, 0)];
  float p1 = pressureIn[id.xy - uint2(1, 0)];
  float p2 = pressureIn[id.xy + uint2(0, 1)];
  float p3 = pressureIn[id.xy - uint2(0, 1)];
  pressureOut[id.xy] = (p0 + p1 + p2 + p3 - pressureDivergence[id.xy]) / 4.0;
}

// Subtracts the pressure gradient, leaving a velocity that neither gathers nor spreads.
Texture2D<float> projectPressure : register(t0);
Texture2D<float2> projectVelocity : register(t1);
RWTexture2D<float2> projectOut : register(u0);
[numthreads(16, 16, 1)] void smoke_project(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  projectOut.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  if (IsEdge(id.xy, size)) { projectOut[id.xy] = 0; return; }
  float p0 = projectPressure[id.xy + uint2(1, 0)];
  float p1 = projectPressure[id.xy - uint2(1, 0)];
  float p2 = projectPressure[id.xy + uint2(0, 1)];
  float p3 = projectPressure[id.xy - uint2(0, 1)];
  projectOut[id.xy] = projectVelocity[id.xy] - float2(p0 - p1, p2 - p3) * 0.5 * dt;
}

// Carries the motion over to a grid of another size, when the page is resized.
Texture2D<float2> resampleIn : register(t0);
RWTexture2D<float2> resampleOut : register(u0);
[numthreads(16, 16, 1)] void smoke_resample(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  resampleOut.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  float2 uv = (float2(id.xy) + 0.5) / float2(size);
  resampleOut[id.xy] = IsEdge(id.xy, size) ? float2(0, 0) : resampleIn.SampleLevel(linearClamp, uv, 0);
}

// --- Colour ---

cbuffer Colour : register(b0) {
  float4 stops[5];   // sRGB, dark to light
  float4 background; // the page under the smoke
  float2 resolution; // pixels
  float time;        // seconds, wrapped
  float strength;    // how much colour shows at full speed, 0...1
  float grain;       // film grain, to keep dark gradients from banding
  uint seed;         // changes every frame, for the grain
  float fadeFrom;    // the smoke fades into the page from this height (0 top, 1 bottom) down
};

float Hash21(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }

float ValueNoise(float2 p) {
  float2 i = floor(p);
  float2 f = frac(p);
  float2 s = f * f * (3.0 - 2.0 * f);
  return lerp(lerp(Hash21(i), Hash21(i + float2(1, 0)), s.x),
              lerp(Hash21(i + float2(0, 1)), Hash21(i + float2(1, 1)), s.x), s.y);
}

// Uniform noise in 0...1 for one pixel and frame.
float GrainAt(uint2 p, uint frame) {
  uint h = p.x * 1973u + p.y * 9277u + frame * 26699u;
  h = (h ^ (h >> 16)) * 0x7feb352du;
  h = (h ^ (h >> 15)) * 0x846ca68bu;
  h ^= h >> 16;
  return float(h) / 4294967295.0;
}

// The five stops read like a five-texel strip with linear filtering.
float3 Palette(float t) {
  float x = clamp(t * 5.0 - 0.5, 0.0, 4.0);
  int i = min(int(floor(x)), 3);
  return lerp(stops[i].rgb, stops[i + 1].rgb, x - float(i));
}

Texture2D<float2> smokeVelocity : register(t0);
float4 smoke_colour(Screen input) : SV_Target {
  // Drawn from inside the grid's still border, which would show as a dark line along the page's edges.
  float2 cells;
  smokeVelocity.GetDimensions(cells.x, cells.y);
  float2 vel = smokeVelocity.SampleLevel(linearClamp, lerp(1.5 / cells, 1.0 - 1.5 / cells, input.uv), 0);
  float speed = clamp(length(vel) * 2.2, 0.0, 1.0);
  float shimmer = ValueNoise(input.uv * 6.0 + time * 0.15) * 0.06 - 0.03;
  float t = clamp(speed + shimmer, 0.0, 1.0);
  float fade = 1.0 - smoothstep(fadeFrom, 1.0, input.uv.y);
  float3 colour = lerp(background.rgb, Palette(t), t * strength * fade);
  // Grain only where there is smoke, so the page below stays clean.
  colour += (GrainAt(uint2(input.uv * resolution), seed) - 0.5) * grain * fade * min(1.0, t * 4.0);
  return float4(clamp(colour, 0.0, 1.0), 1.0);
}
