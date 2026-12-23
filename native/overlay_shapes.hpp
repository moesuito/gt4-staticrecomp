// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: the drawing language of the menu. A frame is a list of shapes in window pixels, drawn in order; the renderer
// (native/hw_gs/hud/hw_shape_layer.*) draws the whole list as instanced quads, so a moving menu costs the processor almost nothing at
// any resolution. The shader (native/hw_gs/shaders/menu_shapes.frag) and the fixture's own painter follow the rules written here.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace gt4::overlay {

struct Colour {
  float r = 1, g = 1, b = 1, a = 1;  // straight alpha, 0..1, in the picture's own encoding
};
constexpr Colour rgb(std::uint32_t hex, float alpha = 1.0f) {
  return {static_cast<float>((hex >> 16) & 0xFFu) / 255.0f, static_cast<float>((hex >> 8) & 0xFFu) / 255.0f, static_cast<float>(hex & 0xFFu) / 255.0f, alpha};
}
constexpr Colour mix(const Colour &a, const Colour &b, float t) {
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

enum class ShapeKind : int {
  box = 0,    // rounded rectangle; with `border`, only its outline, that many pixels inwards
  ring = 1,   // part of a circle inscribed in the box, `border` thick, round ends, from `start` over `sweep` radians, clockwise from +x
  glyph = 2,  // the atlas at (u, v), one texel per pixel, times the colour
  glass = 3,  // rounded rectangle showing the blurred picture behind the menu, tinted by the colour's alpha
};

// 7 x vec4, the layout of the shader's storage buffer.
struct Shape {
  float x = 0, y = 0, w = 0, h = 0;
  Colour colour, colour_end;           // along the gradient; the same without one
  float radius = 0, border = 0, blur = 0, angle = 0;  // blur: the edge fades over this many pixels each way. angle: clockwise, about the centre
  float gradient_x = 0, gradient_y = 0;               // the gradient's direction across the box; (0, 0) is none
  float u = 0, v = 0;                                 // glyph: atlas texel. ring: start and sweep
  float clip_left = -1e6f, clip_top = -1e6f, clip_right = 1e6f, clip_bottom = 1e6f;
  float kind = 0, opacity = 1, unused0 = 0, unused1 = 0;
};
static_assert(sizeof(Shape) == 7 * 16);

struct Atlas {
  static constexpr int kSize = 1024;  // square, one byte of coverage per texel
  std::vector<std::uint8_t> texels = std::vector<std::uint8_t>(static_cast<std::size_t>(kSize) * kSize, std::uint8_t{0});
  std::uint64_t revision = 0;  // grows when a glyph was added
};

inline constexpr std::size_t kMaxShapes = 2048;

}  // namespace gt4::overlay
