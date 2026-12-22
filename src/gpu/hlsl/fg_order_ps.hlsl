// MCLA GPU renderer -- frame generation: the front buffer's channel order (framegen.h).
//
// android: the front buffer is read through the Swap's fetch, its swizzle in the view; the scene
// image straight from the EDRAM target. One texel: 1 when the front buffer matches the scene with
// red and blue exchanged, 0 when as is -- whichever differs less over a 32x18 grid (the HUD covers
// only part of it).

#include "host_pass_common.hlsli"

struct OrderPush {
  uint front;
  uint scene;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<OrderPush> g_push;
#else
ConstantBuffer<OrderPush> g_push : register(b0, space4);
#endif

float4 main(float4 position : SV_Position) : SV_Target {
  float2 size;
  g_textures[g_push.scene].GetDimensions(size.x, size.y);
  float same = 0.0f;
  float swapped = 0.0f;
  for (int y = 0; y < 18; ++y) {
    for (int x = 0; x < 32; ++x) {
      const int2 at = int2((float2(x, y) + 0.5f) / float2(32.0f, 18.0f) * size);
      const float3 f = g_textures[g_push.front].Load(int3(at, 0)).rgb;
      const float3 s = g_textures[g_push.scene].Load(int3(at, 0)).rgb;
      same += dot(abs(f - s), float3(1.0f, 1.0f, 1.0f));
      swapped += dot(abs(f - s.bgr), float3(1.0f, 1.0f, 1.0f));
    }
  }
  return float4(swapped < same ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
}
