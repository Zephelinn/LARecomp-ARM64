// MCLA GPU renderer -- frame generation: one level of the luma pyramid the motion search runs on
// (framegen.h).
//
// android: each texel holds (previous frame's luma, current frame's luma), the 2x2 box of the level
// above it: one bilinear tap at the corner the four share. FG_FIRST reads the two scene images
// (luma in alpha, post_luma_ps); the other levels read the level above.

#include "host_pass_common.hlsli"
#include "host_pass_samplers.hlsli"

struct PyramidPush {
  uint prev;  // FG_FIRST: the previous scene image; otherwise the level above
  uint cur;   // FG_FIRST: the current scene image
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<PyramidPush> g_push;
#else
ConstantBuffer<PyramidPush> g_push : register(b0, space4);
#endif

float4 main(float4 position : SV_Position) : SV_Target {
  float2 size;
  g_textures[g_push.prev].GetDimensions(size.x, size.y);
  // Output pixel (x, y) covers input texels 2x..2x+1: their shared corner.
  const float2 uv = floor(position.xy) * 2.0f / size + 1.0f / size;
  const SamplerState s = g_samplers[kSamplerLinearClamp];
#if FG_FIRST
  return float4(g_textures[g_push.prev].SampleLevel(s, uv, 0).a,
                g_textures[g_push.cur].SampleLevel(s, uv, 0).a, 0.0f, 0.0f);
#else
  return float4(g_textures[g_push.prev].SampleLevel(s, uv, 0).rg, 0.0f, 0.0f);
#endif
}
