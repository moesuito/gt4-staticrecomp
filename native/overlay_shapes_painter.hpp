// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the rules of native/hw_gs/shaders/menu_shapes.frag on the processor, for the fixtures and the pictures a person checks.
#pragma once

#include "overlay_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace gt4::overlay {

struct Canvas {
  int width, height;
  std::vector<float> rgb;  // three per pixel, 0..1
};

inline void paint(Canvas &canvas, const std::vector<Shape> &shapes, const Atlas &atlas) {
  const Canvas behind = canvas;  // the fixtures give a picture that is already soft: the glass needs no blur here
  const auto smooth = [](float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
  };
  for (const Shape &shape : shapes) {
    const int kind = static_cast<int>(shape.kind);
    const float half_w = shape.w / 2, half_h = shape.h / 2, cx = shape.x + half_w, cy = shape.y + half_h;
    const float s = std::sin(shape.angle), c = std::cos(shape.angle), grow = shape.blur + 1;
    const float reach_x = std::fabs(c) * (half_w + grow) + std::fabs(s) * (half_h + grow), reach_y = std::fabs(s) * (half_w + grow) + std::fabs(c) * (half_h + grow);
    const int x0 = std::max({0, static_cast<int>(cx - reach_x), static_cast<int>(std::ceil(shape.clip_left - 0.5f))});
    const int x1 = std::min({canvas.width, static_cast<int>(cx + reach_x) + 1, static_cast<int>(std::floor(std::min(shape.clip_right, 1e6f) - 0.5f)) + 1});
    const int y0 = std::max({0, static_cast<int>(cy - reach_y), static_cast<int>(std::ceil(shape.clip_top - 0.5f))});
    const int y1 = std::min({canvas.height, static_cast<int>(cy + reach_y) + 1, static_cast<int>(std::floor(std::min(shape.clip_bottom, 1e6f) - 0.5f)) + 1});
    for (int py = y0; py < y1; ++py) {
      for (int px = x0; px < x1; ++px) {
        const float dx = static_cast<float>(px) + 0.5f - cx, dy = static_cast<float>(py) + 0.5f - cy;
        const float x = dx * c + dy * s, y = -dx * s + dy * c;
        float cover = 0;
        if (kind == static_cast<int>(ShapeKind::glyph)) {
          if (std::fabs(x) >= half_w || std::fabs(y) >= half_h) continue;
          const int u = static_cast<int>(shape.u + x + half_w), v = static_cast<int>(shape.v + y + half_h);
          cover = static_cast<float>(atlas.texels[static_cast<std::size_t>(v) * Atlas::kSize + static_cast<std::size_t>(u)]) / 255.0f;
        } else {
          float d;
          if (kind == static_cast<int>(ShapeKind::ring)) {
            const float middle = half_w - shape.border / 2, half_sweep = std::min(std::fabs(shape.v) / 2, 3.14159265f), centre = shape.u + shape.v / 2;
            const float qx = x * std::cos(centre) + y * std::sin(centre), qy = std::fabs(-x * std::sin(centre) + y * std::cos(centre));
            d = (std::atan2(qy, qx) <= half_sweep ? std::fabs(std::hypot(x, y) - middle)
                                                  : std::hypot(qx - middle * std::cos(half_sweep), qy - middle * std::sin(half_sweep))) - shape.border / 2;
          } else {
            const float r = std::min({shape.radius, half_w, half_h}), qx = std::fabs(x) - half_w + r, qy = std::fabs(y) - half_h + r;
            d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
            if (shape.border > 0) d = std::max(d, -(d + shape.border));
          }
          cover = shape.blur > 0 ? 1 - smooth(-shape.blur, shape.blur, d) : std::clamp(0.5f - d, 0.0f, 1.0f);
        }
        if (cover <= 0) continue;
        Colour colour = shape.colour;
        if (kind != static_cast<int>(ShapeKind::glyph) && (shape.gradient_x != 0 || shape.gradient_y != 0)) {
          colour = mix(shape.colour, shape.colour_end, std::clamp((x / half_w * shape.gradient_x + y / half_h * shape.gradient_y) * 0.5f + 0.5f, 0.0f, 1.0f));
        }
        const std::size_t at = (static_cast<std::size_t>(py) * static_cast<std::size_t>(canvas.width) + static_cast<std::size_t>(px)) * 3;
        float rgb[3] = {colour.r, colour.g, colour.b};
        if (kind == static_cast<int>(ShapeKind::glass)) {
          for (std::size_t channel = 0; channel < 3; ++channel) rgb[channel] = behind.rgb[at + channel] + (rgb[channel] - behind.rgb[at + channel]) * colour.a;
          colour.a = 1;
        }
        const float alpha = colour.a * cover * shape.opacity;
        for (std::size_t channel = 0; channel < 3; ++channel) canvas.rgb[at + channel] += (rgb[channel] - canvas.rgb[at + channel]) * alpha;
      }
    }
  }
}

}  // namespace gt4::overlay
