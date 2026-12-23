// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: one quad per shape of the menu (native/overlay_shapes.hpp), grown by its soft edge and turned about its centre.
#version 450

struct Shape {
  vec4 box;
  vec4 colour;
  vec4 colour_end;
  vec4 style;     // radius, border, blur, angle
  vec4 gradient;  // direction x and y, u and v
  vec4 clip;
  vec4 misc;      // kind, opacity
};

layout(std430, set = 0, binding = 0) readonly buffer Shapes { Shape shapes[]; };
layout(push_constant) uniform Window { vec2 size; } window;

layout(location = 0) flat out int shape_index;
layout(location = 1) out vec2 local;  // pixels from the shape's centre, before the turn

void main() {
  const Shape shape = shapes[gl_InstanceIndex];
  const vec2 corner = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1)) * 2.0 - 1.0;
  local = corner * (shape.box.zw * 0.5 + shape.style.z + (shape.misc.x == 2.0 ? 0.0 : 1.0));
  const float s = sin(shape.style.w), c = cos(shape.style.w);
  const vec2 turned = vec2(local.x * c - local.y * s, local.x * s + local.y * c);
  const vec2 place = shape.box.xy + shape.box.zw * 0.5 + turned;
  gl_Position = vec4(place / window.size * 2.0 - 1.0, 0.0, 1.0);
  shape_index = gl_InstanceIndex;
}
