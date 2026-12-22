// MCLA GPU renderer -- frame generation: block motion at one pyramid level (framegen.h).
//
// android: for each texel p of the level, the offset m (level texels) with cur(p) ~ prev(p + m),
// by the sum of absolute luma differences over a 4x4 patch (bilinear, so it reaches between
// texels). The coarsest level searches every whole offset within `radius`; the finer ones start
// from the coarser field at p and its four neighbours and from zero (what stays put on the screen:
// the chase car, the HUD), keep the best, then refine it by one texel and by half a texel. The
// result is written in full-resolution pixels, so every level's field has one unit.

#include "host_pass_common.hlsli"
#include "host_pass_samplers.hlsli"

struct MotionPush {
  uint pyramid;  // this level: (prev luma, cur luma)
  uint coarse;   // the coarser level's field (unused when radius > 0)
  float scale;   // full-resolution pixels per texel of this level
  int radius;    // > 0: the coarsest level's exhaustive search radius, in texels
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<MotionPush> g_push;
#else
ConstantBuffer<MotionPush> g_push : register(b0, space4);
#endif

static float g_cur[16];

float Cost(float2 p, float2 m, float2 inv) {
  const Texture2D<float4> t = g_textures[g_push.pyramid];
  const SamplerState s = g_samplers[kSamplerLinearClamp];
  float cost = 0.0f;
  [unroll] for (int i = 0; i < 16; ++i) {
    const float2 o = float2(float(i & 3) - 1.5f, float(i >> 2) - 1.5f);
    cost += abs(g_cur[i] - t.SampleLevel(s, (p + o + m) * inv, 0).r);
  }
  // Ties go to the smaller motion: flat areas stay still instead of drifting.
  return cost + 0.002f * dot(abs(m), float2(1.0f, 1.0f));
}

void Try(float2 p, float2 m, float2 inv, inout float best, inout float2 best_m) {
  const float c = Cost(p, m, inv);
  if (c < best) {
    best = c;
    best_m = m;
  }
}

float4 main(float4 position : SV_Position) : SV_Target {
  const Texture2D<float4> t = g_textures[g_push.pyramid];
  const SamplerState s = g_samplers[kSamplerLinearClamp];
  float2 size;
  t.GetDimensions(size.x, size.y);
  const float2 inv = 1.0f / size;
  const float2 p = position.xy;
  [unroll] for (int i = 0; i < 16; ++i) {
    const float2 o = float2(float(i & 3) - 1.5f, float(i >> 2) - 1.5f);
    g_cur[i] = t.SampleLevel(s, (p + o) * inv, 0).g;
  }
  float best = 1e30f;
  float2 best_m = float2(0.0f, 0.0f);
  if (g_push.radius > 0) {
    const int r = g_push.radius;
    for (int y = -r; y <= r; ++y) {
      for (int x = -r; x <= r; ++x) {
        Try(p, float2(x, y), inv, best, best_m);
      }
    }
  } else {
    const Texture2D<float4> c = g_textures[g_push.coarse];
    const float to_level = 1.0f / g_push.scale;
    Try(p, float2(0.0f, 0.0f), inv, best, best_m);
    Try(p, c.SampleLevel(s, p * inv, 0).xy * to_level, inv, best, best_m);
    Try(p, c.SampleLevel(s, (p + float2(2.0f, 0.0f)) * inv, 0).xy * to_level, inv, best, best_m);
    Try(p, c.SampleLevel(s, (p - float2(2.0f, 0.0f)) * inv, 0).xy * to_level, inv, best, best_m);
    Try(p, c.SampleLevel(s, (p + float2(0.0f, 2.0f)) * inv, 0).xy * to_level, inv, best, best_m);
    Try(p, c.SampleLevel(s, (p - float2(0.0f, 2.0f)) * inv, 0).xy * to_level, inv, best, best_m);
  }
  // Refine: one texel, then half a texel, around the best so far.
  [unroll] for (int step = 0; step < 2; ++step) {
    const float d = step == 0 ? 1.0f : 0.5f;
    const float2 center = best_m;
    Try(p, center + float2(-d, -d), inv, best, best_m);
    Try(p, center + float2(0.0f, -d), inv, best, best_m);
    Try(p, center + float2(d, -d), inv, best, best_m);
    Try(p, center + float2(-d, 0.0f), inv, best, best_m);
    Try(p, center + float2(d, 0.0f), inv, best, best_m);
    Try(p, center + float2(-d, d), inv, best, best_m);
    Try(p, center + float2(0.0f, d), inv, best, best_m);
    Try(p, center + float2(d, d), inv, best, best_m);
  }
  return float4(best_m * g_push.scale, 0.0f, 0.0f);
}
