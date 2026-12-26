// SPDX-License-Identifier: MIT
// smaa_common.glsl for GLSL 3.30 and GLSL ES 3.00: uniforms, no fma, no textureGather.
precision highp sampler2D;

uniform vec4 rt_metrics; // 1/width, 1/height, width, height

#define SMAA_RT_METRICS rt_metrics
#define SMAA_PRESET_HIGH 1
#define SMAA_CUSTOM_SL 1

// SMAA's luma edges need gamma-encoded colour and the input is linear.
vec4 SmaaEdgeFetch(sampler2D tex, vec2 coord) {
    return vec4(sqrt(max(textureLod(tex, coord, 0.0).rgb, vec3(0.0))), 1.0);
}
#define SMAATexture2D(tex) sampler2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) textureLod(tex, coord, 0.0)
#define SMAASampleLevelZeroPoint(tex, coord) textureLod(tex, coord, 0.0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) textureLodOffset(tex, coord, 0.0, offset)
#define SMAASample(tex, coord) texture(tex, coord)
#if SMAA_PASS == 0
#define SMAASamplePoint(tex, coord) SmaaEdgeFetch(tex, coord)
#else
#define SMAASamplePoint(tex, coord) texture(tex, coord)
#endif
#define SMAASampleOffset(tex, coord, offset) textureOffset(tex, coord, offset)
#define SMAA_FLATTEN
#define SMAA_BRANCH
#define lerp(a, b, t) mix(a, b, t)
#define saturate(a) clamp(a, 0.0, 1.0)
#define mad(a, b, c) ((a) * (b) + (c))
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define int2 ivec2
#define int3 ivec3
#define int4 ivec4
#define bool2 bvec2
#define bool3 bvec3
#define bool4 bvec4
