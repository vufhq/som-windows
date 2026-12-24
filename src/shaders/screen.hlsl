#include "screen.hlsli"

Screen screen_vertex(uint id : SV_VertexID) {
  float2 p = float2((id << 1) & 2, id & 2);
  Screen o;
  o.position = float4(p * 2.0 - 1.0, 0.0, 1.0);
  o.uv = float2(p.x, 1.0 - p.y);
  return o;
}
