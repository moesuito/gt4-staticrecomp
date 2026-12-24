#version 450
#extension GL_ARB_fragment_shader_interlock : require
layout(pixel_interlock_ordered) in;
layout(set = 0, binding = 1, r32ui) uniform coherent uimage2D target;
layout(push_constant) uniform Push { uint a; } pc;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    // Never true, which only the driver's optimiser finds out. Without this line, or with a condition that can be true,
    // the pipeline compiles.
    if (pc.a != pc.a) discard;
    beginInvocationInterlockARB();
    imageStore(target, p, uvec4(imageLoad(target, p).x + 1u));
    endInvocationInterlockARB();
}
