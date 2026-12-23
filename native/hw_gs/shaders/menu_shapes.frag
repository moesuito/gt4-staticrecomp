// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the menu's shapes (native/overlay_shapes.hpp says what each one is). Premultiplied output.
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
layout(set = 0, binding = 1) uniform sampler2D atlas;
layout(set = 0, binding = 2) uniform sampler2D behind;  // the picture, small
layout(push_constant) uniform Window { vec2 size; } window;

layout(location = 0) flat in int shape_index;
layout(location = 1) in vec2 local;
layout(location = 0) out vec4 result;

float box_distance(vec2 p, vec2 half_size, float radius) {
  const float r = min(radius, min(half_size.x, half_size.y));
  const vec2 q = abs(p) - half_size + r;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float ring_distance(vec2 p, float radius, float thickness, float start, float sweep) {
  const float middle = radius - thickness * 0.5;
  const float half_sweep = min(abs(sweep) * 0.5, 3.14159265);
  const float centre = start + sweep * 0.5;
  // Turned so that the arc is symmetric about +x, then folded.
  const vec2 q = vec2(p.x * cos(centre) + p.y * sin(centre), abs(-p.x * sin(centre) + p.y * cos(centre)));
  const vec2 end = middle * vec2(cos(half_sweep), sin(half_sweep));
  const bool beside = atan(q.y, q.x) <= half_sweep;
  return (beside ? abs(length(p) - middle) : length(q - end)) - thickness * 0.5;
}

// A soft blur of the small picture: two rings of eight samples and the centre.
vec3 blurred(vec2 uv) {
  const vec2 texel = 1.0 / vec2(textureSize(behind, 0));
  vec3 sum = texture(behind, uv).rgb * 2.0;
  for (int i = 0; i < 8; ++i) {
    const float turn = float(i) * 0.785398163;
    const vec2 direction = vec2(cos(turn), sin(turn)) * texel;
    sum += texture(behind, uv + direction * 1.6).rgb * 1.5 + texture(behind, uv + direction.yx * 3.4).rgb * 0.75;
  }
  return sum / 20.0;
}

void main() {
  const Shape shape = shapes[shape_index];
  if (any(lessThan(gl_FragCoord.xy, shape.clip.xy)) || any(greaterThan(gl_FragCoord.xy, shape.clip.zw))) discard;
  const vec2 half_size = shape.box.zw * 0.5;
  const float border = shape.style.y, blur = shape.style.z;
  const int kind = int(shape.misc.x);

  float cover;
  if (kind == 2) {
    cover = texture(atlas, (shape.gradient.zw + local + half_size) / vec2(textureSize(atlas, 0))).r;
  } else {
    float d;
    if (kind == 1) {
      d = ring_distance(local, half_size.x, border, shape.gradient.z, shape.gradient.w);
    } else {
      d = box_distance(local, half_size, shape.style.x);
      if (border > 0.0) d = max(d, -(d + border));
    }
    cover = blur > 0.0 ? 1.0 - smoothstep(-blur, blur, d) : clamp(0.5 - d, 0.0, 1.0);
  }

  vec4 colour = shape.colour;
  if (kind != 2 && dot(shape.gradient.xy, shape.gradient.xy) > 0.0) {
    colour = mix(shape.colour, shape.colour_end, clamp(dot(local / half_size, shape.gradient.xy) * 0.5 + 0.5, 0.0, 1.0));
  }
  if (kind == 3) colour = vec4(mix(blurred(gl_FragCoord.xy / window.size), colour.rgb, colour.a), 1.0);
  const float alpha = colour.a * cover * shape.misc.y;
  result = vec4(colour.rgb * alpha, alpha);
}
