// "seersucker" from shader.gallery: several travelling wave sources radiate at once and their phases sum,
// so the field puckers into shifting bands like crinkled seersucker cloth. A fine dot grid samples that
// interference: dots brighten and swell on the crests and sink in the troughs. The gallery's shared
// post-processing follows as a second pass. Translated from the Mac's SeersuckerShader.swift.
//
// SPDX-License-Identifier: MIT
// SPDX-FileCopyrightText: 2026 E. T. Carter <support@shader.gallery>
#include "screen.hlsli"

cbuffer Field : register(b0) {
  float4 palette[4];
  float2 resolution; // pixels
  float time;
  float pixelRatio;
  float refScale;    // sizes the grid; the gallery derives it from the canvas, a card fixes it
  float spacing;
  float dotSize;
  float swell;
  float wavelength;
  float waveSpeed;
  float sources;
  float spread;
  float fieldGlow;
  float glow;
  float crisp;
  float contrast;
  float rotate;      // degrees
  float rainbow;     // how much of the hue wheel mixes into the palette
};

float3 PaletteRamp(float h) {
  float3 c = lerp(palette[0].rgb, palette[1].rgb, smoothstep(0.00, 0.34, h));
  c = lerp(c, palette[2].rgb, smoothstep(0.33, 0.67, h));
  c = lerp(c, palette[3].rgb, smoothstep(0.66, 1.00, h));
  return c;
}

float2 SourceAt(int i, float n, float2 ctr, float radius, float t) {
  float a = (float(i) / n) * 6.2831853 + t * 0.08 + float(i) * 0.6;
  return ctr + float2(cos(a), sin(a)) * radius;
}

float4 seersucker_field(Screen input) : SV_Target {
  const float BG = 0.039;
  float pr = pixelRatio;
  float2 res = resolution;
  float2 at = input.uv * res;
  float2 fc = float2(at.x, res.y - at.y); // the original's bottom-left origin
  float2 ctr = res * 0.5;
  float t = time;

  float3 col = float3(BG, BG, 0.047);

  float2 q = fc - ctr;
  float r = rotate * 0.017453293;
  float ca = cos(r), sa = sin(r);
  q = float2(ca * q.x + sa * q.y, -sa * q.x + ca * q.y); // by columns (ca, -sa) and (sa, ca)
  float2 pf = q + ctr;

  float space = spacing * refScale * pr;
  float2 cellId = floor(pf / space);
  float2 dotCtr = (cellId + 0.5) * space;
  float2 local = pf - dotCtr;

  float nSrc = max(floor(sources + 0.5), 2.0);
  float radius = spread * max(res.x, res.y);
  float wl = max(wavelength, 20.0) * pr;

  float sumCell = 0.0;
  float sumPix = 0.0;
  [unroll] for (int i = 0; i < 5; i++) {
    if (float(i) < nSrc) {
      float2 s = SourceAt(i, nSrc, ctr, radius, t);
      sumCell += sin((distance(dotCtr, s) / wl) * 6.2831853 - t * waveSpeed);
      sumPix += sin((distance(pf, s) / wl) * 6.2831853 - t * waveSpeed);
    }
  }
  float mCell = clamp(0.5 + 0.5 * (sumCell / nSrc) * contrast, 0.0, 1.0);
  float mPix = clamp(0.5 + 0.5 * (sumPix / nSrc) * contrast, 0.0, 1.0);

  float huePix = frac((atan2(pf.y - ctr.y, pf.x - ctr.x) + 3.14159265) / 6.2831853 + t * 0.012);
  col += PaletteRamp(huePix) * mPix * mPix * (0.22 * fieldGlow);

  float ss = pr * refScale;
  float minPx = 0.7 * pr;
  float dotR = max((2.0 * dotSize) * (0.4 + swell * mCell) * ss, minPx);
  float dDot = length(local) - dotR;
  float aa = lerp(1.4, 0.3, clamp(crisp, 0.0, 1.0)) * pr;
  float mask = 1.0 - smoothstep(-aa, aa, dDot);

  float2 d = dotCtr - ctr;
  float hue = frac((atan2(d.y, d.x) + 3.14159265) / 6.2831853 + t * 0.012);
  float3 wheel = 0.55 + 0.45 * cos(6.2831853 * hue + float3(0.0, 2.094, 4.188));
  float3 dotCol = lerp(PaletteRamp(hue), wheel, rainbow);

  col += dotCol * mask * (0.35 + 1.0 * mCell) * glow;

  float ign = frac(52.9829189 * frac(dot(fc + t * 1.7, float2(0.06711056, 0.00583715))));
  col += (ign - 0.5) / 255.0;
  return float4(col, 1.0);
}

cbuffer Post : register(b0) {
  float2 postResolution;
  float postTime;
  float grain;
  float grainSize;
  float grainSpeed;
  float aberration;
  float vignette;
  float exposure;
  float postContrast;
  float saturation;
  float bloom;
  float bloomRadius; // pixels
  float dither;
};

float Hash(float2 p) {
  p = frac(p * float2(123.34, 345.45));
  p += dot(p, p + 34.345);
  return frac(p.x * p.y);
}

Texture2D<float4> field : register(t0);
float3 At(float2 uv) { return field.SampleLevel(linearClamp, uv, 0).rgb; }

float4 seersucker_post(Screen input) : SV_Target {
  float2 uv = input.uv;
  float2 at = uv * postResolution;
  float2 frag = float2(at.x, postResolution.y - at.y);
  float2 toC = uv - 0.5;

  float2 off = toC * aberration;
  float3 col = float3(At(uv + off).r, At(uv).g, At(uv - off).b);

  float3 sum = 0.0;
  [unroll] for (int i = 0; i < 12; i++) {
    float fi = float(i) + 0.5;
    float ang = fi * 2.39996323;
    float rad = sqrt(fi / 12.0) * bloomRadius;
    float3 s = At(uv + float2(cos(ang), sin(ang)) * rad / postResolution);
    sum += s * max(max(max(s.r, s.g), s.b) - 0.55, 0.0);
  }
  col += sum * (bloom / 12.0);

  col *= exposure;
  col = (col - 0.5) * postContrast + 0.5;
  float l = dot(col, float3(0.299, 0.587, 0.114));
  col = lerp(float3(l, l, l), col, saturation);
  col *= clamp(1.0 - vignette * dot(toC, toC) * 2.0, 0.0, 1.0);

  float2 cell = floor(frag / max(grainSize, 1.0));
  float fr = floor(postTime * grainSpeed);
  float n = Hash(cell + fr * float2(63.7, 31.3)) - 0.5;
  float lum = dot(col, float3(0.299, 0.587, 0.114));
  col += n * grain * clamp(1.0 - abs(lum - 0.5) * 1.1, 0.4, 1.0);

  float dd = frac(52.9829189 * frac(dot(frag + frac(postTime), float2(0.06711056, 0.00583715)))) - 0.5;
  col += dd * dither / 255.0;
  return float4(clamp(col, 0.0, 1.0), 1.0);
}
