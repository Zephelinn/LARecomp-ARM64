// MCLA GPU renderer -- frame generation: the frame halfway between two guest frames (framegen.h).
//
// android: with m the motion field (cur(x) ~ prev(x + m), full-resolution pixels), what is at p
// halfway was at p - m/2 in the current scene and at p + m/2 in the previous one. The field is
// per block (4x4 pixels, matched over 16x16), so at an object's edge -- a car against the road,
// the player's car that stays put while the world moves -- its value is the wrong object's. Each
// pixel therefore picks its own motion among candidates: the 3x3 field texels around it, the
// texels the best of those points to half a motion either way (fast motion: what passes through
// p came from further off), and zero. A candidate's cost is how well the two scenes agree along
// it at p (five taps of the half-resolution luma, fg_pyramid_ps's level 0). The two taps of the
// best one are averaged where they agree and the current one is kept where they do not
// (something was uncovered or covered).
// The HUD: wherever the front buffer differs from the current scene, the guest drew over it after
// the composite; those pixels are the front buffer's, so the HUD stays sharp and in place. Written
// in the front buffer's channel order (fg_order_ps), as the present expects of a front buffer.

#include "host_pass_common.hlsli"
#include "host_pass_samplers.hlsli"

struct InterpPush {
  uint prev;     // scene images, luma in alpha
  uint cur;
  uint front;    // the front buffer, as the present reads it
  uint motion;   // the finest motion field
  uint order;    // fg_order_ps's texel
  float hud_threshold;
  uint pyramid;  // level 0: (previous, current) luma at half resolution
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<InterpPush> g_push;
#else
ConstantBuffer<InterpPush> g_push : register(b0, space4);
#endif

// How badly the two scenes disagree along m at p; taps two pixels apart.
float Cost(Texture2D<float4> pyramid, SamplerState s, float2 p, float2 m, float2 inv) {
  const float2 a = (p + 0.5f * m) * inv;
  const float2 b = (p - 0.5f * m) * inv;
  const float2 dx = float2(2.0f, 0.0f) * inv;
  const float2 dy = float2(0.0f, 2.0f) * inv;
  float c = abs(pyramid.SampleLevel(s, a, 0).r - pyramid.SampleLevel(s, b, 0).g);
  c += abs(pyramid.SampleLevel(s, a + dx, 0).r - pyramid.SampleLevel(s, b + dx, 0).g);
  c += abs(pyramid.SampleLevel(s, a - dx, 0).r - pyramid.SampleLevel(s, b - dx, 0).g);
  c += abs(pyramid.SampleLevel(s, a + dy, 0).r - pyramid.SampleLevel(s, b + dy, 0).g);
  c += abs(pyramid.SampleLevel(s, a - dy, 0).r - pyramid.SampleLevel(s, b - dy, 0).g);
  // Ties to the smaller motion: flat areas match anything.
  return c + 0.0005f * length(m);
}

float4 main(float4 position : SV_Position) : SV_Target {
  const SamplerState s = g_samplers[kSamplerLinearClamp];
  float2 size;
  g_textures[g_push.cur].GetDimensions(size.x, size.y);
  const float2 inv = 1.0f / size;
  const float2 p = position.xy;
  const Texture2D<float4> motion = g_textures[g_push.motion];
  const Texture2D<float4> pyramid = g_textures[g_push.pyramid];
  float2 field_size;
  motion.GetDimensions(field_size.x, field_size.y);
  const int2 field_max = int2(field_size) - 1;
  const int2 at_field = int2(p * field_size * inv);

  float2 best = float2(0.0f, 0.0f);
  float best_cost = Cost(pyramid, s, p, best, inv);
  [unroll] for (int y = -1; y <= 1; ++y) {
    [unroll] for (int x = -1; x <= 1; ++x) {
      const float2 m = motion.Load(int3(clamp(at_field + int2(x, y), 0, field_max), 0)).xy;
      const float c = Cost(pyramid, s, p, m, inv);
      if (c < best_cost) {
        best_cost = c;
        best = m;
      }
    }
  }
  // What passes through p may come from a block half a motion away.
  const float2 seed = best;
  [unroll] for (int k = 0; k < 2; ++k) {
    const float2 q = p + (k == 0 ? -0.5f : 0.5f) * seed;
    const float2 m =
        motion.Load(int3(clamp(int2(q * field_size * inv), 0, field_max), 0)).xy;
    const float c = Cost(pyramid, s, p, m, inv);
    if (c < best_cost) {
      best_cost = c;
      best = m;
    }
  }

  const float4 a = g_textures[g_push.prev].SampleLevel(s, (p + 0.5f * best) * inv, 0);
  const float4 b = g_textures[g_push.cur].SampleLevel(s, (p - 0.5f * best) * inv, 0);
  const float agree = saturate(1.0f - (abs(a.a - b.a) - 0.04f) * 10.0f);
  float3 rgb = lerp(b.rgb, 0.5f * (a.rgb + b.rgb), agree);

  const int2 at = int2(p);
  const bool swap = g_textures[g_push.order].Load(int3(0, 0, 0)).r > 0.5f;
  const float3 front = g_textures[g_push.front].Load(int3(at, 0)).rgb;
  float3 scene = g_textures[g_push.cur].Load(int3(at, 0)).rgb;
  if (swap) {
    scene = scene.bgr;
    rgb = rgb.bgr;
  }
  const float3 d = abs(front - scene);
  if (max(d.r, max(d.g, d.b)) > g_push.hud_threshold) {
    rgb = front;
  }
  return float4(rgb, 1.0f);
}
