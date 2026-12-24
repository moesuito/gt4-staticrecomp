#version 450
#extension GL_ARB_fragment_shader_interlock : require
layout(pixel_interlock_ordered) in;
layout(set = 0, binding = 1, r32ui) uniform coherent uimage2D target;
layout(push_constant) uniform Push { uint a; } pc;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    // The control: this condition can be true.
    if (pc.a != 7u) discard;
    beginInvocationInterlockARB();
    imageStore(target, p, uvec4(imageLoad(target, p).x + 1u));
    endInvocationInterlockARB();
}
