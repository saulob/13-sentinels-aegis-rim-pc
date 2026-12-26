// SPDX-FileCopyrightText: Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
// SPDX-License-Identifier: MIT
// fsr.comp as a pixel stage for GLSL 3.30 and GLSL ES 3.00, which have neither compute shaders nor textureGather.
#version 330 core
#extension GL_GOOGLE_include_directive : require
precision highp sampler2D;

uniform sampler2D tex0;
uniform uvec4 constants[4];

out vec4 color;

uint BitfieldExtract(uint value, int offset, int bits) {
    return (value >> uint(offset)) & ((1u << uint(bits)) - 1u);
}
uint BitfieldInsert(uint base, uint value, int offset, int bits) {
    uint mask = ((1u << uint(bits)) - 1u) << uint(offset);
    return (base & ~mask) | ((value << uint(offset)) & mask);
}
#define bitfieldExtract BitfieldExtract
#define bitfieldInsert BitfieldInsert
// Only the unused half-precision constants need these.
#define packHalf2x16(value) 0u
#define unpackHalf2x16(value) vec2(0.0)

#define A_GPU 1
#define A_GLSL 1
#define A_SKIP_EXT 1
#include "fsr/ffx_a.h"

#if SAMPLE_EASU
#define FSR_EASU_F 1
vec4 Gather(vec2 p, int channel) {
    ivec2 last = textureSize(tex0, 0) - 1;
    ivec2 first = ivec2(floor(p * vec2(last + 1) - 0.5));
    ivec2 low = clamp(first, ivec2(0), last), high = clamp(first + 1, ivec2(0), last);
    return vec4(texelFetch(tex0, ivec2(low.x, high.y), 0)[channel], texelFetch(tex0, high, 0)[channel],
                texelFetch(tex0, ivec2(high.x, low.y), 0)[channel], texelFetch(tex0, low, 0)[channel]);
}
AF4 FsrEasuRF(AF2 p) { return Gather(p, 0); }
AF4 FsrEasuGF(AF2 p) { return Gather(p, 1); }
AF4 FsrEasuBF(AF2 p) { return Gather(p, 2); }
#else
#define FSR_RCAS_F 1
AF4 FsrRcasLoadF(ASU2 p) { return texelFetch(tex0, clamp(p, ivec2(0), textureSize(tex0, 0) - 1), 0); }
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}
#endif
#include "fsr/ffx_fsr1.h"

void main() {
    AF3 c;
    AU2 position = AU2(gl_FragCoord.xy);
#if SAMPLE_EASU
    FsrEasuF(c, position, constants[0], constants[1], constants[2], constants[3]);
#else
    FsrRcasF(c.r, c.g, c.b, position, constants[0]);
#endif
    color = vec4(c, 1.0);
}
