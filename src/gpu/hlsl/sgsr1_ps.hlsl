// MCLA GPU renderer -- Snapdragon Game Super Resolution 1, the present's one-pass upscale (present.h).
//
// android: Qualcomm's SGSR1 mobile filter (thirdparty/sgsr1, BSD-3-Clause, Copyright (c) 2023
// Qualcomm Innovation Center, Inc.) in RGBA mode, the integration of its sgsr1_shader_mobile.hlsl
// with the taps through the bindless heap and the linear clamp sampler. Any ratio in one pass: the
// pass draws the letterbox from the gamma-applied front buffer, uv being the pixel's place in it.

#include "host_pass_common.hlsli"
#include "host_pass_samplers.hlsli"

struct SgsrPush {
  uint source;          // the input image, a bindless 2D slot
  float2 origin;        // the letterbox's top-left on the target
  float2 output_size_inv;  // 1 / the letterbox's size
  float2 input_size;    // the input's size in texels
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<SgsrPush> g_push;
#else
ConstantBuffer<SgsrPush> g_push : register(b0, space4);
#endif

half4 SGSRRGBH(float2 p) {
  return half4(g_textures[g_push.source].SampleLevel(g_samplers[kSamplerLinearClamp], p, 0));
}
half4 SGSRH(float2 p, uint channel) {
  Texture2D<float4> t = g_textures[g_push.source];
  SamplerState s = g_samplers[kSamplerLinearClamp];
  if (channel == 0) return half4(t.GatherRed(s, p));
  if (channel == 1) return half4(t.GatherGreen(s, p));
  if (channel == 2) return half4(t.GatherBlue(s, p));
  return half4(t.GatherAlpha(s, p));
}

#define SGSR_MOBILE
#include "sgsr1/sgsr1_mobile.h"

float4 main(float4 position : SV_Position) : SV_Target {
  const float2 uv = (position.xy - g_push.origin) * g_push.output_size_inv;
  const float4 viewport_info = float4(1.0f / g_push.input_size, g_push.input_size);
  half4 color = half4(0, 0, 0, 1);
  SgsrYuvH(color, uv, viewport_info);
  return float4(color);
}
