// SPDX-License-Identifier: MIT
//
// TASK-090 step 5: brings a depth attachment up to date with the GS words of its target, where something other than a draw with
// that attachment wrote them. Copyright (c) 2026 GT4Recomp contributors. Clean room (decision 0070).
//
// Drawn with core2_self_copy.vert, the depth test at ALWAYS; the scissor says which pixels. The low 24 bits of the word (Z24) times
// 2^-32, as hw_pixel_uber.frag (HWR_ROP=3) writes them: exact in a 32-bit float.
#version 450

layout(set = 0, binding = 2, r32ui) uniform readonly uimage2D hw_depth;

void main() {
    const uint word = imageLoad(hw_depth, ivec2(gl_FragCoord.xy)).x;
    gl_FragDepth = float(word & 0x00FFFFFFu) * (1.0 / 4294967296.0);
}
