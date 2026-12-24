// ImGui's own pixel shader, with less colour.
cbuffer Tone : register(b0) { float saturation; };

struct Input {
  float4 position : SV_POSITION;
  float4 color : COLOR0;
  float2 uv : TEXCOORD0;
};

SamplerState sampler0 : register(s0);
Texture2D texture0 : register(t0);

float4 tone(Input input) : SV_Target {
  float4 c = input.color * texture0.Sample(sampler0, input.uv);
  float l = dot(c.rgb, float3(0.2126, 0.7152, 0.0722));
  return float4(lerp(float3(l, l, l), c.rgb, saturation), c.a);
}
