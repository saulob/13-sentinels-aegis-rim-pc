// SPDX-License-Identifier: MIT
#version 330 core
#extension GL_GOOGLE_include_directive : require

#define SMAA_INCLUDE_VS 0
#define SMAA_INCLUDE_PS 1
#include "gl_smaa_common.glsl"
#include "smaa/SMAA.hlsl"

in vec2 texcoord;
in vec2 pixcoord;
in vec4 offset[3];

out vec4 color;

uniform sampler2D tex0;
#if SMAA_PASS >= 1
uniform sampler2D tex1;
#endif
#if SMAA_PASS == 1
uniform sampler2D tex2;
#endif

void main() {
#if SMAA_PASS == 0
    color = vec4(SMAALumaEdgeDetectionPS(texcoord, offset, tex0), 0.0, 0.0);
#elif SMAA_PASS == 1
    color = SMAABlendingWeightCalculationPS(texcoord, pixcoord, offset, tex0, tex1, tex2, vec4(0.0));
#else
    color = SMAANeighborhoodBlendingPS(texcoord, offset[0], tex0, tex1);
#endif
}
