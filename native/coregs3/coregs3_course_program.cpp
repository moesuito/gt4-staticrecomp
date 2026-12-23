#include "coregs3_course_program.hpp"

#include "coregs3_course_item.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

// Every product must be rounded before it is added, as VU1's MADD does in this project's model.
#pragma clang fp contract(off)

namespace gt4::coregs3::course {
namespace {

// ---- VU1 arithmetic, as the recompiled microcode computes it -------------------------------------------------------
// IEEE single, round to nearest; a denormal is zero, infinity and NaN are the largest finite value, signs are kept.
// A `float` in this file has already been through `normal`, so ordinary comparisons are the VU's MINI and CLIP.

constexpr std::uint32_t kSignBit = 0x80000000u;
constexpr std::uint32_t kExponentBits = 0x7F800000u;
constexpr std::uint32_t kLargest = 0x7F7FFFFFu;

float normal(std::uint32_t bits) {
  const std::uint32_t exponent = bits & kExponentBits;
  if (exponent == 0) bits &= kSignBit;
  else if (exponent == kExponentBits) bits = (bits & kSignBit) | kLargest;
  return std::bit_cast<float>(bits);
}
float normal(float value) { return normal(std::bit_cast<std::uint32_t>(value)); }

float add(float a, float b) { return normal(a + b); }
float subtract(float a, float b) { return normal(a - b); }
float multiply(float a, float b) { return normal(a * b); }
float minimum(float a, float b) { return a <= b ? a : b; }

// DIV 1, w: the quotient is computed in double and cut, not rounded, to single. 1/0 is the largest value.
float reciprocal(float w) {
  if (w == 0.0f) return std::copysign(std::bit_cast<float>(kLargest), w);
  const std::uint64_t quotient = std::bit_cast<std::uint64_t>(1.0 / static_cast<double>(w));
  const std::uint32_t sign = static_cast<std::uint32_t>(quotient >> 32) & kSignBit;
  const int exponent = static_cast<int>((quotient >> 52) & 0x7FFu) - 1023 + 127;
  if (exponent <= 0) return normal(sign);
  if (exponent >= 255) return normal(sign | kLargest);
  return normal(sign | (static_cast<std::uint32_t>(exponent) << 23) |
                (static_cast<std::uint32_t>(quotient >> 29) & 0x7FFFFFu));
}

// FTOI0 and FTOI4: scale, cut toward zero, saturate.
std::uint32_t to_fixed(float value, float scale) {
  const float scaled = value * scale;
  if (scaled >= 2147483648.0f) return 0x7FFFFFFFu;
  if (scaled < -2147483648.0f) return 0x80000000u;
  return static_cast<std::uint32_t>(static_cast<std::int32_t>(scaled));
}

// ITOF: the project's model cuts toward zero where the host would round a large integer up.
float from_integer(std::int32_t value) {
  float result = static_cast<float>(value);
  const double exact = value;
  if (std::fabs(static_cast<double>(result)) > std::fabs(exact)) result = std::nextafterf(result, 0.0f);
  return result;
}

struct Vec4 {
  float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
};

Vec4 load(const Qword &bits) { return {normal(bits[0]), normal(bits[1]), normal(bits[2]), normal(bits[3])}; }
Vec4 add(const Vec4 &a, const Vec4 &b) { return {add(a.x, b.x), add(a.y, b.y), add(a.z, b.z), add(a.w, b.w)}; }
Vec4 subtract(const Vec4 &a, const Vec4 &b) {
  return {subtract(a.x, b.x), subtract(a.y, b.y), subtract(a.z, b.z), subtract(a.w, b.w)};
}
Vec4 multiply(const Vec4 &a, const Vec4 &b) {
  return {multiply(a.x, b.x), multiply(a.y, b.y), multiply(a.z, b.z), multiply(a.w, b.w)};
}
Vec4 multiply(const Vec4 &a, float b) { return multiply(a, Vec4{b, b, b, b}); }
Vec4 minimum(const Vec4 &a, const Vec4 &b) {
  return {minimum(a.x, b.x), minimum(a.y, b.y), minimum(a.z, b.z), minimum(a.w, b.w)};
}

struct Registers {
  Vec4 column[4], scale, offset, limit, guard;
};

Registers load(const CourseConstants &constants) {
  Registers registers;
  for (std::size_t i = 0; i < 4; ++i) registers.column[i] = load(constants.column[i]);
  registers.scale = load(constants.scale);
  registers.offset = load(constants.offset);
  registers.limit = load(constants.limit);
  registers.guard = load(constants.guard);
  return registers;
}

// ---- Stages --------------------------------------------------------------------------------------------------------

// CLIP: one bit per plane, against |w|. The clipper walks the planes from the highest bit to the lowest.
enum PlaneBit : unsigned { kRight = 1, kLeft = 2, kTop = 4, kBottom = 8, kFar = 16, kNear = 32 };

unsigned clip_flags(const Vec4 &p) {
  const float limit = std::fabs(p.w);
  unsigned flags = 0;
  if (p.x > limit) flags |= kRight;
  if (p.x < -limit) flags |= kLeft;
  if (p.y > limit) flags |= kTop;
  if (p.y < -limit) flags |= kBottom;
  if (p.z > limit) flags |= kFar;
  if (p.z < -limit) flags |= kNear;
  return flags;
}

// 0x2308..0x2320: ((c0 * x + c1 * y) + c2 * z) + c3, each step rounded.
Vec4 to_clip_space(const Registers &registers, const Vec4 &p) {
  Vec4 sum = multiply(registers.column[0], p.x);
  sum = add(sum, multiply(registers.column[1], p.y));
  sum = add(sum, multiply(registers.column[2], p.z));
  return add(sum, registers.column[3]);
}

// 0x2348, 0x2378: min(clip, limit) / w. Lane w is min(w, fog distance) / w: 1 up to the fog distance, then falling as
// 1/w. That lane, scaled and offset with the others, is the fog.
Vec4 project(const Registers &registers, const Vec4 &clip, float q) {
  return multiply(minimum(clip, registers.limit), q);
}

// 0x23E0..0x2410: offset + projected * scale in 28.4 fixed point. `adc_bias` is added to the offset's w lane first: 2048
// or 3072, which after FTOI4 sets bit 15, the ADC bit of XYZF2, and leaves the fog byte (bits 4..11) alone.
Vec4 to_viewport(const Registers &registers, const Vec4 &projected, float adc_bias) {
  Vec4 offset = registers.offset;
  if (adc_bias != 0.0f) offset.w = add(offset.w, adc_bias);
  return add(offset, multiply(projected, registers.scale));
}

Qword to_xyzf(const Vec4 &viewport) {
  return {to_fixed(viewport.x, 16.0f), to_fixed(viewport.y, 16.0f), to_fixed(viewport.z, 16.0f),
          to_fixed(viewport.w, 16.0f)};
}

// 0x2380: (u, v, 1) * Q. Lane w is not part of the GS's STQ and differs between the loops, so it is left at zero.
Qword to_stq(float u, float v, float q) {
  return {std::bit_cast<std::uint32_t>(multiply(u, q)), std::bit_cast<std::uint32_t>(multiply(v, q)),
          std::bit_cast<std::uint32_t>(q), 0u};
}

// The z lane of an outer product (OPMULA, OPMSUB): a.x * b.y - b.x * a.y.
float cross_z(const Vec4 &a, const Vec4 &b) { return subtract(multiply(a.x, b.y), multiply(b.x, a.y)); }

// ---- The clipper, 0x2FE0..0x3D48 -----------------------------------------------------------------------------------

struct ClipVertex {
  Vec4 position;  // clip space
  float u = 0.0f, v = 0.0f;
  Vec4 colour;
  Vec4 guarded;   // position * guard: the distances to the planes are measured on this one
  unsigned flags = 0;
};

ClipVertex make_clip_vertex(const Registers &registers, const Vec4 &position, float u, float v, const Vec4 &colour) {
  ClipVertex vertex{position, u, v, colour, multiply(position, registers.guard), 0};
  vertex.flags = clip_flags(vertex.guarded);
  return vertex;
}

// 0x32A0, 0x32A8: w + p for the negative planes and p - w for the positive ones.
float plane_distance(const ClipVertex &vertex, unsigned plane) {
  const Vec4 &p = vertex.guarded;
  switch (plane) {
  case kNear: return add(p.z, p.w);
  case kFar: return subtract(p.z, p.w);
  case kBottom: return add(p.y, p.w);
  case kTop: return subtract(p.y, p.w);
  case kLeft: return add(p.x, p.w);
  default: return subtract(p.x, p.w);
  }
}

// 0x3228..0x3290: the crossing of edge a-b with the plane, (b * da - a * db) * (1 / (da - db)) for every attribute.
ClipVertex intersect(const Registers &registers, const ClipVertex &a, const ClipVertex &b, unsigned plane) {
  const float da = plane_distance(a, plane), db = plane_distance(b, plane);
  const float q = reciprocal(subtract(da, db));
  const auto blend = [&](float from, float to) { return subtract(multiply(to, da), multiply(from, db)); };
  const auto blend4 = [&](const Vec4 &from, const Vec4 &to) {
    return subtract(multiply(to, da), multiply(from, db));
  };
  const Vec4 position = blend4(a.position, b.position);
  ClipVertex vertex;
  vertex.position = multiply(position, q);
  vertex.u = multiply(blend(a.u, b.u), q);
  vertex.v = multiply(blend(a.v, b.v), q);
  vertex.colour = multiply(blend4(a.colour, b.colour), q);
  vertex.guarded = multiply(multiply(position, registers.guard), q);  // guard first, then 1/d (0x3250, 0x3278)
  vertex.flags = clip_flags(vertex.guarded);
  return vertex;
}

// Cuts one triangle against the planes it crosses and emits the polygon as a strip. False: nothing is left.
bool clip_triangle(const Registers &registers, const std::array<ClipVertex, 3> &triangle, float adc_bias,
                   std::vector<CourseVertex> &out) {
  std::vector<ClipVertex> polygon(triangle.begin(), triangle.end());
  const auto all_flags = [](const std::vector<ClipVertex> &list) {
    unsigned flags = 0;
    for (const ClipVertex &vertex : list) flags |= vertex.flags;
    return flags;
  };
  for (const unsigned plane : {kNear, kFar, kBottom, kTop, kLeft, kRight}) {
    if ((all_flags(polygon) & plane) == 0) continue;
    std::vector<ClipVertex> kept;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
      const ClipVertex &a = polygon[i], &b = polygon[(i + 1) % polygon.size()];
      if ((a.flags & plane) == 0) kept.push_back(a);
      if ((a.flags & plane) != (b.flags & plane)) kept.push_back(intersect(registers, a, b, plane));
    }
    if (kept.size() < 3) return false;  // 0x3308
    polygon = std::move(kept);
  }

  // 0x3BD0..0x3CF0: first, last, second, last but one, ... turns the convex polygon into a strip. Only its first vertex
  // carries ADC; the second does not need it, because the packet's PRIM restarts the GS's strip. Unlike the direct path,
  // the colour is rounded (+ 0.5).
  out.clear();
  std::size_t front = 0, back = polygon.size() - 1;
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    const ClipVertex &vertex = polygon[i % 2 == 0 ? front++ : back--];
    const float q = reciprocal(vertex.position.w);
    const Vec4 colour = add(vertex.colour, Vec4{0.5f, 0.5f, 0.5f, 0.5f});
    CourseVertex emitted;
    emitted.stq = to_stq(vertex.u, vertex.v, q);
    emitted.rgba = {to_fixed(colour.x, 1.0f), to_fixed(colour.y, 1.0f), to_fixed(colour.z, 1.0f),
                    to_fixed(colour.w, 1.0f)};
    emitted.xyzf = to_xyzf(to_viewport(registers, project(registers, vertex.position, q), i == 0 ? adc_bias : 0.0f));
    emitted.cull = i < 2 ? CourseCull::strip_start : CourseCull::drawn;
    out.push_back(emitted);
  }
  return true;
}

// The clip loops of the one-sided outputs add 3072 instead of 2048 for ADC (0x2800), so that adding it twice still sets
// bit 15.
bool has_clipper(CourseOutput output) { return output >= CourseOutput::clip_two_sided; }
bool has_facing(CourseOutput output) {
  return output != CourseOutput::two_sided && output != CourseOutput::clip_two_sided;
}
bool keeps_positive(CourseOutput output) {
  return output == CourseOutput::keep_positive || output == CourseOutput::clip_keep_positive;
}

// The facing of the triangle that ends at strip vertex `k`, on the projected positions before the viewport and the
// fixed-point cut. The edge that starts at an even vertex is always the first operand, so the strip's alternating
// winding cancels out. A zero area is culled on both sides.
bool faces_away(CourseOutput output, const Vec4 *triangle, std::size_t k) {
  const Vec4 older = subtract(triangle[0], triangle[1]);
  const Vec4 newer = subtract(triangle[1], triangle[2]);
  const Vec4 &even = k % 2 == 0 ? older : newer, &odd = k % 2 == 0 ? newer : older;
  if (output == CourseOutput::clip_keep_negative) return !(cross_z(odd, even) > 0.0f);  // 0x2C40
  const float area = cross_z(even, odd);                                                // 0x2910, 0x21B8
  return keeps_positive(output) ? !(area > 0.0f) : !(area < 0.0f);
}

// 0x2EA0..0x2F50: the same question for a triangle about to be clipped, asked in clip space because a vertex may be
// behind the eye: the sign of the determinant of the three (x, y, w).
bool faces_away_before_clip(const Registers &registers, CourseOutput output, const std::array<Vec4, 3> &clip,
                            std::size_t k) {
  const Vec4 edge1 = subtract(clip[1], clip[0]), edge2 = subtract(clip[2], clip[0]);
  const bool swapped = keeps_positive(output) == (k % 2 != 0);  // which of 0x2EF0 / 0x2F00 runs
  const Vec4 &a = swapped ? edge2 : edge1, &b = swapped ? edge1 : edge2;
  const float ax = a.x, ay = a.y, aw = add(0.0f, a.w), bx = b.x, by = b.y, bw = add(0.0f, b.w);
  const float normal_x = subtract(multiply(ay, bw), multiply(by, aw));
  const float normal_y = subtract(multiply(aw, bx), multiply(bw, ax));
  const float normal_w = subtract(multiply(ax, by), multiply(bx, ay));
  const float w0 = add(0.0f, multiply(clip[0].w, registers.guard.w));
  float determinant = multiply(w0, normal_w);
  determinant = add(determinant, multiply(clip[0].x, normal_x));
  determinant = add(determinant, multiply(clip[0].y, normal_y));
  return !(determinant > 0.0f);
}

}  // namespace

const char *course_output_name(CourseOutput output) noexcept {
  switch (output) {
  case CourseOutput::two_sided: return "1EC8 two-sided";
  case CourseOutput::keep_positive: return "2058 keep-positive";
  case CourseOutput::keep_negative: return "2070 keep-negative";
  case CourseOutput::clip_two_sided: return "2300 clip two-sided";
  case CourseOutput::clip_keep_positive: return "27A8 clip keep-positive";
  case CourseOutput::clip_keep_negative: return "2AD8 clip keep-negative";
  }
  return "?";
}

const char *course_cull_name(CourseCull cull) noexcept {
  switch (cull) {
  case CourseCull::drawn: return "drawn";
  case CourseCull::strip_start: return "strip start";
  case CourseCull::outside: return "outside";
  case CourseCull::clipped: return "clipped";
  case CourseCull::facing: return "facing";
  }
  return "?";
}

bool decode_course_stub(std::uint32_t entry, CourseStub &stub) noexcept {
  constexpr std::uint32_t kDirect = 0x1B08u, kDispatching = 0x1CE8u, kStride = 0x28u, kStubs = 12u;
  static_assert(kDirect + kStubs * kStride == kDispatching);
  if (entry < kDirect || entry >= kDispatching + kStubs * kStride) return false;
  const bool dispatches = entry >= kDispatching;
  const std::uint32_t offset = entry - (dispatches ? kDispatching : kDirect);
  const std::uint32_t index = offset / kStride, within = offset % kStride;
  if (within != 0 && within != 8) return false;
  stub.output = static_cast<CourseOutput>(index / 2);
  stub.dispatches_itop = dispatches;
  stub.loads_constants = within == 0;
  stub.kicks_state = index % 2 == 0;
  return true;
}

void convert_course_input(CourseVertexInput &vertex) noexcept {
  for (std::uint32_t &lane : vertex.position)
    lane = std::bit_cast<std::uint32_t>(from_integer(static_cast<std::int32_t>(lane)));
  for (std::uint32_t &lane : vertex.uv)
    lane = std::bit_cast<std::uint32_t>(from_integer(static_cast<std::int32_t>(lane)) * (1.0f / 4096.0f));
}

bool run_course_program(const CourseConstants &constants, const CourseStub &stub,
                        std::span<const CourseVertexInput> vertices, std::span<const std::uint32_t> strip_lengths,
                        CourseResult &result, std::string &error) {
  result.strip.clear();
  result.polygons.clear();
  std::size_t covered = 0;
  for (const std::uint32_t length : strip_lengths) {
    if (length < 3) {
      error = "a strip has fewer than three vertices";
      return false;
    }
    covered += length;
  }
  if (covered != vertices.size()) {
    error = "the strips do not cover the vertices";
    return false;
  }

  const CourseOutput output = stub.output;
  const Registers registers = load(constants);
  const std::size_t count = vertices.size();
  std::vector<Vec4> clip(count), projected(count);
  std::vector<float> q(count), u(count), v(count);
  std::vector<unsigned> flags(count);
  for (std::size_t i = 0; i < count; ++i) {
    CourseVertexInput in = vertices[i];
    if (stub.dispatches_itop) convert_course_input(in);
    const Vec4 position{normal(in.position[0]), normal(in.position[1]), normal(in.position[2]), 0.0f};
    u[i] = normal(in.uv[0]);
    v[i] = normal(in.uv[1]);
    clip[i] = to_clip_space(registers, position);
    q[i] = reciprocal(clip[i].w);
    projected[i] = project(registers, clip[i], q[i]);
    flags[i] = clip_flags(clip[i]);
  }

  const bool one_sided_clip = has_clipper(output) && has_facing(output);
  const float adc_bias = one_sided_clip ? 3072.0f : 2048.0f;
  result.strip.resize(count);
  std::size_t first = 0;
  for (const std::uint32_t length : strip_lengths) {
    for (std::size_t k = 0; k < length; ++k) {
      const std::size_t i = first + k;
      CourseCull cull = CourseCull::drawn;
      if (k < 2) {
        cull = CourseCull::strip_start;
      } else if (has_clipper(output) && (flags[i - 2] | flags[i - 1] | flags[i]) != 0) {
        if ((flags[i - 2] & flags[i - 1] & flags[i]) != 0) {
          cull = CourseCull::outside;  // 0x2470..0x24A0
        } else {
          // Leaving the screen is allowed as long as the triangle stays inside the guard band (0x2478..0x24E8).
          const auto guarded = [&](std::size_t at) { return clip_flags(multiply(clip[at], registers.guard)); };
          if ((guarded(i - 2) | guarded(i - 1) | guarded(i)) != 0) {
            cull = CourseCull::clipped;
            if (!has_facing(output) ||
                !faces_away_before_clip(registers, output, {clip[i - 2], clip[i - 1], clip[i]}, k)) {
              std::array<ClipVertex, 3> triangle;
              for (std::size_t corner = 0; corner < 3; ++corner) {
                const std::size_t at = i - 2 + corner;
                Vec4 colour;
                colour.x = from_integer(static_cast<std::int32_t>(vertices[at].colour[0]));
                colour.y = from_integer(static_cast<std::int32_t>(vertices[at].colour[1]));
                colour.z = from_integer(static_cast<std::int32_t>(vertices[at].colour[2]));
                colour.w = from_integer(static_cast<std::int32_t>(vertices[at].colour[3]));
                triangle[corner] = make_clip_vertex(registers, clip[at], u[at], v[at], colour);
              }
              std::vector<CourseVertex> polygon;
              if (clip_triangle(registers, triangle, adc_bias, polygon)) result.polygons.push_back(std::move(polygon));
            }
          }
        }
      }
      Vec4 viewport = to_viewport(registers, projected[i], cull == CourseCull::drawn ? 0.0f : adc_bias);
      if (k >= 2 && has_facing(output) && faces_away(output, &projected[i - 2], k)) {
        if (one_sided_clip) {
          viewport.w = add(viewport.w, adc_bias);  // 0x2A38: on top of an ADC the clip test may have set already
        } else {
          viewport = to_viewport(registers, projected[i], adc_bias);  // 0x22D0
        }
        if (cull == CourseCull::drawn) cull = CourseCull::facing;
      }
      CourseVertex &emitted = result.strip[i];
      emitted.stq = to_stq(u[i], v[i], q[i]);
      emitted.rgba = vertices[i].colour;
      emitted.xyzf = to_xyzf(viewport);
      emitted.cull = cull;
    }
    first += length;
  }
  return true;
}

// The cull of run_course_program without its polygons, one vertex at a time, up to the first two depths that differ. A
// triangle that would go to the clipper counts as not drawn: such items never reach the graphics card.
void scan_course_depths(const CourseConstants &constants, const GpuCourseItem &item, const GpuCourseInput *vertices,
                        const CourseWindow &window, CourseDepths &depths) {
  if (depths.varies) return;
  const CourseOutput output = static_cast<CourseOutput>(item.program & 7u);
  const Registers registers = load(constants);
  Vec4 projected[3], clip[3];  // the last three vertices, oldest first
  std::size_t in_strip = 0;
  for (std::uint32_t v = 0; v < item.vertex_count; ++v) {
    if (((item.strip_start[v / 32] >> (v % 32)) & 1u) != 0) in_strip = 0;
    clip[0] = clip[1];
    clip[1] = clip[2];
    projected[0] = projected[1];
    projected[1] = projected[2];
    const Vec4 position{normal(vertices[v].position[0]), normal(vertices[v].position[1]), normal(vertices[v].position[2]), 0.0f};
    clip[2] = to_clip_space(registers, position);
    projected[2] = project(registers, clip[2], reciprocal(clip[2].w));
    const std::size_t k = in_strip++;
    if (k < 2) continue;
    if (has_clipper(output)) {
      const unsigned a = clip_flags(clip[0]), b = clip_flags(clip[1]), c = clip_flags(clip[2]);
      if ((a & b & c) != 0) continue;
      const auto guarded = [&](const Vec4 &p) { return clip_flags(multiply(p, registers.guard)); };
      if ((a | b | c) != 0 && (guarded(clip[0]) | guarded(clip[1]) | guarded(clip[2])) != 0) continue;
    }
    if (has_facing(output) && faces_away(output, projected, k)) continue;
    depths.closes = true;
    std::uint32_t x[3], y[3], z[3];
    for (std::size_t corner = 0; corner < 3; ++corner) {
      const Qword xyzf = to_xyzf(to_viewport(registers, projected[corner], 0.0f));
      x[corner] = xyzf[0], y[corner] = xyzf[1], z[corner] = (xyzf[2] >> 4) & 0xFFFFFFu;
    }
    CourseRect rect;
    if (!front_end_draws(window, x, y, rect)) continue;
    if (!depths.any) depths.first = z[0];
    depths.any = true;
    if (z[0] != depths.first || z[1] != depths.first || z[2] != depths.first) {
      depths.varies = true;
      return;
    }
  }
}

}  // namespace gt4::coregs3::course
