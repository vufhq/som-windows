// One triangle that covers the viewport. `uv` runs 0...1 from the top left.
struct Screen {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

SamplerState linearClamp : register(s0);
