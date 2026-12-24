// What is behind a pane of glass: made smaller, blurred one way and then the other, and tinted.
#include "screen.hlsli"

cbuffer Glass : register(b0) {
  float4 tint;      // mixed over the blurred picture by its alpha
  float2 direction; // one texel, across or down
  float sigma;      // in texels
  float saturation;
};

Texture2D<float4> source : register(t0);

// A quarter of the size: sixteen pixels to one, in four taps between them.
float4 glass_shrink(Screen input) : SV_Target {
  float2 size;
  source.GetDimensions(size.x, size.y);
  float2 o = 1.0 / size;
  float3 c = source.SampleLevel(linearClamp, input.uv + o * float2(-1, -1), 0).rgb + source.SampleLevel(linearClamp, input.uv + o * float2(1, -1), 0).rgb +
             source.SampleLevel(linearClamp, input.uv + o * float2(-1, 1), 0).rgb + source.SampleLevel(linearClamp, input.uv + o * float2(1, 1), 0).rgb;
  return float4(c / 4.0, 1.0);
}

float4 glass_blur(Screen input) : SV_Target {
  int reach = min((int)ceil(sigma * 3.0), 48);
  float3 sum = source.SampleLevel(linearClamp, input.uv, 0).rgb;
  float weight = 1.0;
  // Two texels a tap, sampled between them where their weights balance.
  for (int i = 1; i <= reach; i += 2) {
    float a = exp(-0.5 * i * i / (sigma * sigma)), b = exp(-0.5 * (i + 1) * (i + 1) / (sigma * sigma));
    float w = a + b;
    float2 o = direction * (i + b / w);
    sum += (source.SampleLevel(linearClamp, input.uv + o, 0).rgb + source.SampleLevel(linearClamp, input.uv - o, 0).rgb) * w;
    weight += 2.0 * w;
  }
  float3 c = sum / weight;
  float l = dot(c, float3(0.2126, 0.7152, 0.0722));
  c = lerp(float3(l, l, l), c, saturation);
  return float4(lerp(c, tint.rgb, tint.a), 1.0);
}
