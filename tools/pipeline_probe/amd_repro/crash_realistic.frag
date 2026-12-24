#version 450
#extension GL_ARB_fragment_shader_interlock : require
layout(pixel_interlock_ordered) in;
layout(set = 0, binding = 1, r32ui) uniform coherent uimage2D target;

// How the pattern arises in real code: an alpha test decides which parts of the pixel are written. In this configuration
// every outcome writes something, so the discard below can never happen.
struct Mask { bool rgb; bool alpha; bool depth; };
Mask writes(bool passes) {
    if (passes) return Mask(true, true, true);
    return Mask(true, false, false);
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    Mask m = writes(p.x > 7);
    if (!(m.rgb || m.alpha || m.depth)) discard;
    beginInvocationInterlockARB();
    imageStore(target, p, uvec4(imageLoad(target, p).x + 1u));
    endInvocationInterlockARB();
}
