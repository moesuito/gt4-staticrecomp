#define _CRT_SECURE_NO_WARNINGS  // getenv
#include "coregs3_course_item.hpp"

#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define GT4_COURSE_SSE2 1
#endif

namespace gt4::coregs3::course {
namespace {

const std::uint8_t *qword_at(const std::uint8_t *memory, std::uint32_t index) { return memory + (index & (kVu1Qwords - 1)) * 16u; }

Qword read_qword(const std::uint8_t *memory, std::uint32_t index) {
  Qword value;
  std::memcpy(value.data(), qword_at(memory, index), 16);
  return value;
}

bool infinite(std::uint32_t bits) { return (bits & 0x7F800000u) == 0x7F800000u; }
double value_of(std::uint32_t bits) { return (bits & 0x7F800000u) == 0 ? 0.0 : static_cast<double>(std::bit_cast<float>(bits)); }

struct Bounds {
  float low[4], high[4];
};

// Positions, UVs and colours of the item into the shader's records, as floats, and the bounds of the positions. `infinities`
// is set when float input holds an infinity or a NaN.
void read_vertices(const std::uint8_t *memory, std::uint32_t top, std::uint32_t count, bool integers, GpuCourseInput *out,
                   Bounds &bounds, bool &infinities) {
#ifdef GT4_COURSE_SSE2
  __m128 low = _mm_set1_ps(3.0e38f), high = _mm_set1_ps(-3.0e38f);
  const __m128i exponent = _mm_set1_epi32(0x7F800000);
  __m128i large = _mm_setzero_si128(), odd = _mm_setzero_si128();
  for (std::uint32_t v = 0; v < count; ++v) {
    const __m128i position = _mm_loadu_si128(reinterpret_cast<const __m128i *>(qword_at(memory, top + v)));
    const __m128i uv = _mm_loadu_si128(reinterpret_cast<const __m128i *>(qword_at(memory, top + 0x40u + v)));
    const __m128i colour = _mm_loadu_si128(reinterpret_cast<const __m128i *>(qword_at(memory, top + 0x80u + v)));
    __m128 p, t;
    if (integers) {
      p = _mm_cvtepi32_ps(position);
      t = _mm_mul_ps(_mm_cvtepi32_ps(uv), _mm_set1_ps(1.0f / 4096.0f));
      // Beyond 24 bits the host rounds and the VU cuts: those items take the exact scalar conversion below.
      large = _mm_or_si128(large, _mm_xor_si128(position, _mm_srai_epi32(position, 31)));
      large = _mm_or_si128(large, _mm_and_si128(_mm_xor_si128(uv, _mm_srai_epi32(uv, 31)), _mm_setr_epi32(-1, -1, 0, 0)));
    } else {
      p = _mm_castsi128_ps(position);
      t = _mm_castsi128_ps(uv);
      odd = _mm_or_si128(odd, _mm_and_si128(_mm_cmpeq_epi32(_mm_and_si128(position, exponent), exponent), _mm_setr_epi32(-1, -1, -1, 0)));
      odd = _mm_or_si128(odd, _mm_and_si128(_mm_cmpeq_epi32(_mm_and_si128(uv, exponent), exponent), _mm_setr_epi32(-1, -1, 0, 0)));
    }
    low = _mm_min_ps(low, p);
    high = _mm_max_ps(high, p);
    // position.xyz, uv.x | uv.y, rgba
    const __m128 uuzz = _mm_shuffle_ps(p, t, _MM_SHUFFLE(0, 0, 2, 2));
    _mm_storeu_ps(reinterpret_cast<float *>(&out[v]), _mm_shuffle_ps(p, uuzz, _MM_SHUFFLE(2, 0, 1, 0)));
    out[v].uv[1] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi32(_mm_castps_si128(t), 0x55)));
    const __m128i bytes = _mm_and_si128(colour, _mm_set1_epi32(0xFF));
    const __m128i halves = _mm_packs_epi32(bytes, bytes);
    out[v].rgba = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(halves, halves)));
  }
  _mm_storeu_ps(bounds.low, low);
  _mm_storeu_ps(bounds.high, high);
  alignas(16) std::uint32_t lanes[4];
  _mm_store_si128(reinterpret_cast<__m128i *>(lanes), large);
  const bool exact = ((lanes[0] | lanes[1] | lanes[2]) >> 24) == 0;
  _mm_store_si128(reinterpret_cast<__m128i *>(lanes), odd);
  infinities = (lanes[0] | lanes[1] | lanes[2]) != 0;
  if (exact) return;
#endif
  // The same, one lane at a time, with the reference's own conversion.
  infinities = false;
  for (int axis = 0; axis < 3; ++axis) {
    bounds.low[axis] = 3.0e38f;
    bounds.high[axis] = -3.0e38f;
  }
  for (std::uint32_t v = 0; v < count; ++v) {
    const Qword position = read_qword(memory, top + v), uv = read_qword(memory, top + 0x40u + v), colour = read_qword(memory, top + 0x80u + v);
    CourseVertexInput vertex{{position[0], position[1], position[2]}, {uv[0], uv[1]}, colour};
    if (integers) convert_course_input(vertex);
    out[v].position = vertex.position;
    out[v].uv = vertex.uv;
    out[v].rgba = (colour[0] & 0xFFu) | (colour[1] & 0xFFu) << 8 | (colour[2] & 0xFFu) << 16 | (colour[3] & 0xFFu) << 24;
    for (int axis = 0; axis < 3; ++axis) {
      infinities = infinities || infinite(vertex.position[axis]) || (axis < 2 && infinite(vertex.uv[axis]));
      const float value = std::bit_cast<float>(vertex.position[axis]);
      bounds.low[axis] = std::min(bounds.low[axis], value);
      bounds.high[axis] = std::max(bounds.high[axis], value);
    }
  }
}

// ---- Items with lighting --------------------------------------------------------------------------------------------

// The body routines square the distance to their light with plain single arithmetic, denormals and infinities included, which the
// shader does not follow. With every number zero or within these limits, no step leaves the normal range: a difference of two of
// them is a multiple of 2^-63, so its square is at least 2^-126.
constexpr std::uint32_t kSmallestDistance = 0x2B800000u, kLargestDistance = 0x53800000u;  // 2^-40, 2^40
bool ordinary_distances(const Qword &light_place) {
  for (std::size_t axis = 0; axis < 3; ++axis) {
    const std::uint32_t size = light_place[axis] & 0x7FFFFFFFu;
    if (size >= 0x00800000u && (size < kSmallestDistance || size > kLargestDistance)) return false;
  }
  return true;
}

// Positions, UVs, colours and normals of an item whose lighting the graphics card does, as its program's conversion makes them.
// False for numbers the shader does not get, which are not the game's: the microcode then does the lighting.
bool read_lit_vertices(const std::uint8_t *memory, std::uint32_t top, const ItemProgram &program, const CourseRecord &record, GpuCourseInput *out,
                       Bounds &bounds) {
  const bool body = normals_over_uv(program.lighting), whole_positions = program.conversion != ItemConversion::none;
  const bool whole_uv = program.conversion == ItemConversion::uv_and_normal || program.conversion == ItemConversion::uv;
  const bool whole_normals = program.conversion == ItemConversion::uv_and_normal || program.conversion == ItemConversion::normal_over_uv;
  const std::uint32_t normals_at = top + (body ? 0x40u : 0x80u), count = record.vertex_count;
  auto *normals = reinterpret_cast<std::uint32_t *>(out + count);
#ifdef GT4_COURSE_SSE2
  const __m128 over_127 = _mm_castsi128_ps(_mm_set1_epi32(0x3C010204));
  const __m128i exponent = _mm_set1_epi32(0x7F800000), size = _mm_set1_epi32(0x7FFFFFFF);
  __m128 low = _mm_set1_ps(3.0e38f), high = _mm_set1_ps(-3.0e38f);
  __m128i large = _mm_setzero_si128(), odd = _mm_setzero_si128(), wide = _mm_setzero_si128(), strange = _mm_setzero_si128();
  const auto whole = [&](const __m128i value) {
    large = _mm_or_si128(large, _mm_xor_si128(value, _mm_srai_epi32(value, 31)));
    return _mm_cvtepi32_ps(value);
  };
  const auto real = [&](const __m128i value) {
    odd = _mm_or_si128(odd, _mm_cmpeq_epi32(_mm_and_si128(value, exponent), exponent));
    return _mm_castsi128_ps(value);
  };
  const auto load = [&](std::uint32_t at) { return _mm_loadu_si128(reinterpret_cast<const __m128i *>(qword_at(memory, at))); };
  const __m128i xyz = _mm_setr_epi32(-1, -1, -1, 0), xy = _mm_setr_epi32(-1, -1, 0, 0);
  for (std::uint32_t v = 0; v < count; ++v) {
    const __m128i position = _mm_and_si128(load(top + v), xyz), normal = _mm_and_si128(load(normals_at + v), xyz);
    const __m128 p = whole_positions ? whole(position) : real(position);
    const __m128 n = whole_normals ? _mm_mul_ps(whole(normal), over_127) : real(normal);
    low = _mm_min_ps(low, p);
    high = _mm_max_ps(high, p);
    __m128 t = _mm_setzero_ps();
    if (body) {
      const __m128i colour = load(top + 0x80u + v);
      wide = _mm_or_si128(wide, colour);
      const __m128i halves = _mm_packs_epi32(colour, colour);
      out[v].rgba = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(halves, halves)));
      const __m128i magnitude = _mm_and_si128(_mm_castps_si128(p), size);
      strange = _mm_or_si128(strange, _mm_and_si128(_mm_cmpgt_epi32(magnitude, _mm_set1_epi32(0x007FFFFF)),
                                                    _mm_cmplt_epi32(magnitude, _mm_set1_epi32(static_cast<int>(kSmallestDistance)))));
      strange = _mm_or_si128(strange, _mm_cmpgt_epi32(magnitude, _mm_set1_epi32(static_cast<int>(kLargestDistance))));
    } else {
      const __m128i uv = _mm_and_si128(load(top + 0x40u + v), xy);
      t = whole_uv ? _mm_mul_ps(whole(uv), _mm_set1_ps(1.0f / 4096.0f)) : real(uv);
      out[v].rgba = 0;
    }
    const __m128 uuzz = _mm_shuffle_ps(p, t, _MM_SHUFFLE(0, 0, 2, 2));
    _mm_storeu_ps(reinterpret_cast<float *>(&out[v]), _mm_shuffle_ps(p, uuzz, _MM_SHUFFLE(2, 0, 1, 0)));
    out[v].uv[1] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi32(_mm_castps_si128(t), 0x55)));
    alignas(16) std::uint32_t lanes[4];
    _mm_store_si128(reinterpret_cast<__m128i *>(lanes), _mm_castps_si128(n));
    std::memcpy(normals + 3 * v, lanes, 12);
  }
  _mm_storeu_ps(bounds.low, low);
  _mm_storeu_ps(bounds.high, high);
  const auto any = [](const __m128i value) { return _mm_movemask_epi8(_mm_cmpeq_epi32(value, _mm_setzero_si128())) != 0xFFFF; };
  // Whole numbers beyond 24 bits are cut by the VU and rounded by the host.
  const bool taken = !any(_mm_srli_epi32(large, 24)) && !any(odd) && !any(strange) && !(body && any(_mm_srli_epi32(wide, 8)));
#else
  bool taken = true;
  for (int axis = 0; axis < 3; ++axis) bounds.low[axis] = 3.0e38f, bounds.high[axis] = -3.0e38f;
  const auto lane = [&](std::uint32_t bits, bool whole, float scale) {
    if (!whole) {
      taken = taken && !infinite(bits);
      return bits;
    }
    const std::int32_t value = static_cast<std::int32_t>(bits);
    taken = taken && value > -(1 << 24) && value < (1 << 24);
    return std::bit_cast<std::uint32_t>(static_cast<float>(value) * scale);
  };
  for (std::uint32_t v = 0; v < count; ++v) {
    const Qword position = read_qword(memory, top + v), normal = read_qword(memory, normals_at + v);
    out[v] = GpuCourseInput{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
      out[v].position[axis] = lane(position[axis], whole_positions, 1.0f);
      normals[3 * v + axis] = lane(normal[axis], whole_normals, std::bit_cast<float>(0x3C010204u));
      const float value = std::bit_cast<float>(out[v].position[axis]);
      bounds.low[axis] = std::min(bounds.low[axis], value), bounds.high[axis] = std::max(bounds.high[axis], value);
      const std::uint32_t size = out[v].position[axis] & 0x7FFFFFFFu;
      taken = taken && !(body && size >= 0x00800000u && (size < kSmallestDistance || size > kLargestDistance));
    }
    const Qword second = read_qword(memory, top + 0x40u + v), third = read_qword(memory, top + 0x80u + v);
    for (std::size_t i = 0; i < 2 && !body; ++i) out[v].uv[i] = lane(second[i], whole_uv, 1.0f / 4096.0f);
    for (std::size_t i = 0; i < 4 && body; ++i) {
      taken = taken && third[i] < 256u;
      out[v].rgba |= (third[i] & 0xFFu) << (8 * i);
    }
  }
#endif
  if (record.normal_count > count) {  // whatever lies there, not converted (0x02E0, 0x0340)
    const Qword next = read_qword(memory, normals_at + count);
    std::memcpy(normals + 3 * count, next.data(), 12);
  }
  if ((record.normal_count & 1u) != 0) std::memset(normals + 3 * record.normal_count, 0, 12);
  return taken;
}

// The box test could not rule the clipper out, so the vertices themselves are asked, still with a margin far above the rounding
// of the single arithmetic here: a triangle is safe when its three vertices are inside the guard band, or all beyond one
// frustum plane. False: some triangle is neither. `box` gets the picture of the vertices inside the band, in pixels.
struct ScreenBox {
  double x0 = 1.0e30, y0 = 1.0e30, x1 = -1.0e30, y1 = -1.0e30;
};
bool avoids_clipper(const CourseConstants &constants, const GpuCourseInput *vertices, const CourseRecord &record, double margin,
                    bool &draws, bool &projects, ScreenBox &box) {
  const auto lanes = [](const Qword &q) {
    std::array<float, 4> values;
    for (std::size_t lane = 0; lane < 4; ++lane) values[lane] = static_cast<float>(value_of(q[lane]));
    return values;
  };
  const std::array<float, 4> c0 = lanes(constants.column[0]), c1 = lanes(constants.column[1]), c2 = lanes(constants.column[2]),
                             c3 = lanes(constants.column[3]), guard = lanes(constants.guard);
  const float slack = static_cast<float>(margin);
  draws = false;
  projects = true;
  float low_x = 3.0e38f, low_y = 3.0e38f, high_x = -3.0e38f, high_y = -3.0e38f;  // clip.x / w and clip.y / w
  unsigned inside = 0, beyond[3] = {};  // of the last three vertices
#ifdef GT4_COURSE_SSE2
  const __m128 k0 = _mm_loadu_ps(c0.data()), k1 = _mm_loadu_ps(c1.data()), k2 = _mm_loadu_ps(c2.data()), k3 = _mm_loadu_ps(c3.data());
  const __m128 band = _mm_loadu_ps(guard.data()), sign = _mm_set1_ps(-0.0f), spare = _mm_set1_ps(slack);
#endif
  for (std::uint32_t v = 0; v < record.vertex_count; ++v) {
    if (((record.strip_start[v / 32] >> (v % 32)) & 1u) != 0) inside = beyond[0] = beyond[1] = beyond[2] = 0;
    const float x = std::bit_cast<float>(vertices[v].position[0]), y = std::bit_cast<float>(vertices[v].position[1]),
                z = std::bit_cast<float>(vertices[v].position[2]);
    alignas(16) float clip[4];
    bool held;
    unsigned planes;
#ifdef GT4_COURSE_SSE2
    const __m128 p = _mm_add_ps(_mm_add_ps(_mm_mul_ps(k0, _mm_set1_ps(x)), _mm_mul_ps(k1, _mm_set1_ps(y))),
                                _mm_add_ps(_mm_mul_ps(k2, _mm_set1_ps(z)), k3));
    _mm_store_ps(clip, p);
    const __m128 guarded = _mm_mul_ps(p, band);
    const __m128 limit = _mm_sub_ps(_mm_shuffle_ps(guarded, guarded, 0xFF), spare);
    held = (_mm_movemask_ps(_mm_cmple_ps(_mm_andnot_ps(sign, guarded), limit)) & 7) == 7;
    const __m128 plane = _mm_add_ps(_mm_andnot_ps(sign, _mm_shuffle_ps(p, p, 0xFF)), spare);
    planes = static_cast<unsigned>(_mm_movemask_ps(_mm_cmpgt_ps(p, plane)) & 7) |
             static_cast<unsigned>(_mm_movemask_ps(_mm_cmplt_ps(p, _mm_xor_ps(plane, sign))) & 7) << 3;
#else
    for (std::size_t lane = 0; lane < 4; ++lane) clip[lane] = (c0[lane] * x + c1[lane] * y) + (c2[lane] * z + c3[lane]);
    held = true;
    planes = 0;
    for (std::size_t lane = 0; lane < 3; ++lane) {
      held = held && std::fabs(clip[lane] * guard[lane]) <= clip[3] * guard[3] - slack;
      planes |= clip[lane] > std::fabs(clip[3]) + slack ? 1u << lane : 0u;
      planes |= clip[lane] < -(std::fabs(clip[3]) + slack) ? 8u << lane : 0u;
    }
#endif
    // `inside` counts up to three vertices in a row; a strip start empties the planes, so its first two never decide.
    inside = held ? std::min(inside + 1u, 3u) : 0u;
    beyond[0] = beyond[1];
    beyond[1] = beyond[2];
    beyond[2] = planes | 0x80u;
    if (held) {
      if (clip[3] > 1000.0f * slack) {
        const float over_w = 1.0f / clip[3];
        low_x = std::min(low_x, clip[0] * over_w), high_x = std::max(high_x, clip[0] * over_w);
        low_y = std::min(low_y, clip[1] * over_w), high_y = std::max(high_y, clip[1] * over_w);
      } else {
        projects = false;
      }
    }
    if ((beyond[0] & 0x80u) == 0) continue;  // the strip has fewer than three vertices yet
    if (inside == 3) draws = true;
    else if ((beyond[0] & beyond[1] & beyond[2] & 0x3Fu) == 0) return false;
  }
  const double scale_x = value_of(constants.scale[0]), scale_y = value_of(constants.scale[1]);
  const double offset_x = value_of(constants.offset[0]), offset_y = value_of(constants.offset[1]);
  box.x0 = offset_x + std::min(low_x * scale_x, high_x * scale_x), box.x1 = offset_x + std::max(low_x * scale_x, high_x * scale_x);
  box.y0 = offset_y + std::min(low_y * scale_y, high_y * scale_y), box.y1 = offset_y + std::max(low_y * scale_y, high_y * scale_y);
  return true;
}

// The eight corners of the item's box in clip space decide for all its vertices, because clip space is linear in the position.
// The margin is far above single rounding (1e-5 of the largest term, single rounds at 6e-8).
CourseRefusal place_box(const CourseConstants &constants, CourseOutput output, const Bounds &bounds, const GpuCourseInput *vertices,
                        CourseRecord &record) {
  const bool clips = output >= CourseOutput::clip_two_sided;
  double base[4], size[4], low[3][4], high[3][4];
  for (int lane = 0; lane < 4; ++lane) {
    base[lane] = value_of(constants.column[3][lane]);
    size[lane] = std::fabs(base[lane]);
    for (int axis = 0; axis < 3; ++axis) {
      const double column = value_of(constants.column[axis][lane]);
      low[axis][lane] = column * bounds.low[axis];
      high[axis][lane] = column * bounds.high[axis];
      size[lane] += std::max(std::fabs(low[axis][lane]), std::fabs(high[axis][lane]));
    }
  }
  const double margin = 1.0e-5 * std::max({size[0], size[1], size[2], size[3]});
  const double guard[3] = {value_of(constants.guard[0]), value_of(constants.guard[1]), value_of(constants.guard[2])};
  const double limit[3] = {infinite(constants.limit[0]) ? 3.4e38 : value_of(constants.limit[0]),
                           infinite(constants.limit[1]) ? 3.4e38 : value_of(constants.limit[1]),
                           infinite(constants.limit[2]) ? 3.4e38 : value_of(constants.limit[2])};
  const double guard_w = value_of(constants.guard[3]);
  const double scale_x = value_of(constants.scale[0]), scale_y = value_of(constants.scale[1]);
  const double offset_x = value_of(constants.offset[0]), offset_y = value_of(constants.offset[1]);
  bool inside = true, projects = true;
  unsigned beyond = 0x3Fu;  // planes every corner so far is beyond, against |w| as CLIP does
  double x0 = 1.0e30, y0 = 1.0e30, x1 = -1.0e30, y1 = -1.0e30;
  for (unsigned corner = 0; corner < 8; ++corner) {
    double clip[4];
    for (int lane = 0; lane < 4; ++lane) {
      clip[lane] = base[lane] + ((corner & 1u) != 0 ? high : low)[0][lane] + ((corner & 2u) != 0 ? high : low)[1][lane] +
                   ((corner & 4u) != 0 ? high : low)[2][lane];
    }
    const double w = std::fabs(clip[3]);
    for (int lane = 0; lane < 3; ++lane) {
      if (clips) {
        inside = inside && std::fabs(clip[lane] * guard[lane]) <= clip[3] * guard_w - margin;
        if (!(clip[lane] > w + margin)) beyond &= ~(1u << (2 * lane));
        if (!(clip[lane] < -w - margin)) beyond &= ~(2u << (2 * lane));
      }
      projects = projects && clip[lane] < limit[lane];
    }
    // The projection's own error is then below a thousandth of the picture.
    projects = projects && clip[3] > 1000.0 * margin;
    if (!projects) continue;
    const double x = offset_x + clip[0] / clip[3] * scale_x, y = offset_y + clip[1] / clip[3] * scale_y;
    x0 = std::min(x0, x);
    x1 = std::max(x1, x);
    y0 = std::min(y0, y);
    y1 = std::max(y1, y);
  }
  if (clips) {
    if (beyond != 0) {
      record.draws_nothing = 1;
      record.box = {0, 0, -1, -1};
      return CourseRefusal::none;
    }
    if (!inside) {
      bool draws = false;
      ScreenBox box;
      const bool limits_bind = !projects && !(limit[0] > 1.0e30 && limit[1] > 1.0e30 && limit[2] > 1.0e30);
      if (limits_bind || !avoids_clipper(constants, vertices, record, margin, draws, projects, box)) return CourseRefusal::clipper;
      if (!draws) {
        record.draws_nothing = 1;
        record.box = {0, 0, -1, -1};
        return CourseRefusal::none;
      }
      x0 = box.x0, y0 = box.y0, x1 = box.x1, y1 = box.y1;
    }
    if (!projects) {  // still inside the guard band, which bounds the picture
      if (!(guard[0] > 0.0 && guard[1] > 0.0 && guard_w > 0.0)) return CourseRefusal::clipper;
      const double wide = std::fabs(scale_x) * guard_w / guard[0], tall = std::fabs(scale_y) * guard_w / guard[1];
      x0 = offset_x - wide, x1 = offset_x + wide, y0 = offset_y - tall, y1 = offset_y + tall;
    }
  } else if (!projects) {
    return CourseRefusal::behind_eye;
  }
  // Two pixels for the projection's error and the cut to 12.4.
  const double slack = 2.0 + 0.002 * std::max(std::fabs(scale_x), std::fabs(scale_y));
  x0 -= slack, y0 -= slack, x1 += slack, y1 += slack;
  if (!(x0 >= 0.0 && y0 >= 0.0 && x1 < 4095.0 && y1 < 4095.0)) return CourseRefusal::window;
  record.box = {static_cast<std::int32_t>(x0 * 16.0), static_cast<std::int32_t>(y0 * 16.0), static_cast<std::int32_t>(x1 * 16.0) + 1,
                static_cast<std::int32_t>(y1 * 16.0) + 1};
  return CourseRefusal::none;
}

// S, T and Q of a batch whose Z are all equal are rounded by the front end (chapter 02.4), which needs the vertices for it. A
// textured item is known to be one when neither z nor w of clip space depends on an axis in which its vertices differ: the
// sky, a flat picture through a matrix that only places it, and what has no depth scale at all.
bool has_one_depth(const CourseRecord &record, const Bounds &bounds) {
  if ((record.prim & 0x10u) == 0) return false;
  const auto zero = [](std::uint32_t bits) { return (bits & 0x7F800000u) == 0; };
  if (zero(record.constants.scale[2])) return true;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    const Qword &column = record.constants.column[axis];
    if (bounds.low[axis] != bounds.high[axis] && !(zero(column[2]) && zero(column[3]))) return false;
  }
  return true;
}

// ADC is a bias of 2048 or 3072 on the fog lane that sets bit 15 of XYZF2's last word. It only means "no triangle ends here"
// while the lane itself, offset.w + scale.w * min(w, limit.w) / w, stays in 0..1024; GT4's fog is in 0..255.1 (0x4A40B0).
bool usual_fog(const CourseConstants &constants) {
  const double offset = value_of(constants.offset[3]), scale = value_of(constants.scale[3]);
  // A distance of all ones, the largest value to the VU, is how a draw without fog comes (offset 255, scale 0).
  return offset >= 0.0 && scale >= 0.0 && offset + scale <= 1000.0 && (constants.limit[3] & 0x80000000u) == 0;
}

bool finite(const CourseConstants &constants) {
  std::uint32_t worst = 0;
  const auto look = [&](const Qword &q) {
    for (const std::uint32_t bits : q) worst = std::max(worst, bits & 0x7F800000u);
  };
  for (const Qword &column : constants.column) look(column);
  look(constants.scale);
  look(constants.offset);
  look(constants.guard);
  return worst != 0x7F800000u;
}

}  // namespace

const char *course_refusal_name(CourseRefusal refusal) noexcept {
  switch (refusal) {
  case CourseRefusal::none: return "graphics card";
  case CourseRefusal::other_program: return "other program";
  case CourseRefusal::not_ready: return "renderer not ready";
  case CourseRefusal::tag: return "GIF tag";
  case CourseRefusal::strips: return "strip table";
  case CourseRefusal::numbers: return "infinities";
  case CourseRefusal::fog: return "fog constants";
  case CourseRefusal::clipper: return "may reach the clipper";
  case CourseRefusal::behind_eye: return "reaches the eye plane";
  case CourseRefusal::window: return "leaves the window";
  case CourseRefusal::one_depth: return "one depth";
  }
  return "?";
}

namespace {

// Everything but the vertices: the GIF tag, the strip table and the constants.
CourseRefusal read_frame(const std::uint8_t *memory, std::uint32_t top, const CourseStub &stub, const CourseConstants &held, CourseRecord &record) {
  record = CourseRecord{};
  const Qword tag = read_qword(memory, top + 0xC0u);
  const std::uint32_t count = tag[0] & 0x7FFFu, prim = (tag[1] >> 15) & 0x7FFu;
  const bool strip_tag = (tag[0] & 0x8000u) != 0 && ((tag[1] >> 14) & 1u) != 0 &&   // EOP, PRE
                         ((tag[1] >> 26) & 3u) == 0 && (tag[1] >> 28) == 3u &&      // PACKED, three registers
                         (tag[2] & 0xFFFu) == 0x412u;                               // STQ, RGBAQ, XYZF2
  // A Gouraud triangle strip; a textured one with STQ coordinates.
  const bool gouraud_strip = (prim & 7u) == 4u && (prim & 8u) != 0 && ((prim & 0x10u) == 0 || (prim & 0x100u) == 0);
  if (!strip_tag || !gouraud_strip || count < 3 || count > kMaxItemVertices) return CourseRefusal::tag;

  // Lane w of the UVs: how many strips, then 3 * (length - 2) of each. The program reads the low 16 bits.
  const auto table = [&](std::uint32_t at) {
    std::uint16_t value;
    std::memcpy(&value, qword_at(memory, top + 0x40u + at) + 12, 2);
    return static_cast<std::uint32_t>(value);
  };
  const std::uint32_t strips = table(0);
  if (strips == 0 || strips > kMaxItemVertices / 3) return CourseRefusal::strips;
  std::uint32_t covered = 0;
  for (std::uint32_t s = 0; s < strips; ++s) {
    const std::uint32_t size = table(1 + s);
    if (size == 0 || size % 3 != 0 || covered + size / 3 + 2 > count) return CourseRefusal::strips;
    record.strip_start[covered / 32] |= 1u << (covered % 32);
    covered += size / 3 + 2;
  }
  if (covered != count) return CourseRefusal::strips;

  if (stub.loads_constants) {
    CourseConstants &c = record.constants;
    for (std::uint32_t i = 0; i < 4; ++i) c.column[i] = read_qword(memory, top + 0xC1u + i);
    c.scale = read_qword(memory, top + 0xC5u);
    c.offset = read_qword(memory, top + 0xC6u);
    c.limit = read_qword(memory, top + 0xC7u);
    c.guard = read_qword(memory, top + 0xC8u);
  } else {
    record.constants = held;
  }
  if (!finite(record.constants)) return CourseRefusal::numbers;
  if (!usual_fog(record.constants)) return CourseRefusal::fog;
  record.prim = prim;
  record.vertex_count = count;
  record.output = static_cast<std::uint32_t>(stub.output);
  return CourseRefusal::none;
}

}  // namespace

CourseRefusal read_course_item(const std::uint8_t *memory, std::uint32_t top, const CourseStub &stub, const CourseConstants &held,
                               CourseItemRead &out) noexcept {
  CourseRecord &record = out.record;
  if (const CourseRefusal refusal = read_frame(memory, top, stub, held, record); refusal != CourseRefusal::none) return refusal;
  Bounds bounds;
  bool infinities = false;
  read_vertices(memory, top, record.vertex_count, stub.dispatches_itop, out.vertices.data(), bounds, infinities);
  if (infinities) return CourseRefusal::numbers;
  if (has_one_depth(record, bounds)) return CourseRefusal::one_depth;
  return place_box(record.constants, stub.output, bounds, out.vertices.data(), record);
}

CourseRefusal read_lit_item(const std::uint8_t *memory, std::uint32_t top, const CourseStub &stub, const CourseConstants &held,
                            const ItemProgram &program, CourseItemRead &out) noexcept {
  CourseRecord &record = out.record;
  const bool body = normals_over_uv(program.lighting), converts = program.conversion != ItemConversion::none;
  const bool known = lights_on_graphics_card(program.lighting) &&
                     (!converts || (body ? program.conversion == ItemConversion::normal_over_uv
                                         : program.conversion == ItemConversion::uv_and_normal || program.conversion == ItemConversion::uv));
  if (!known) return CourseRefusal::other_program;
  if (const CourseRefusal refusal = read_frame(memory, top, stub, held, record); refusal != CourseRefusal::none) return refusal;
  record.lighting = static_cast<std::uint32_t>(program.lighting);
  record.normal_count = normals_read(program.lighting, record.vertex_count);
  Bounds bounds;
  if (!read_lit_vertices(memory, top, program, record, out.vertices.data(), bounds)) return CourseRefusal::numbers;
  Qword *light = reinterpret_cast<Qword *>(out.vertices.data() + record.input_count());
  for (std::uint32_t i = 0; i < record.light_qwords(); ++i) light[i] = read_qword(memory, top + kLightBlock + i);
  if (body && !ordinary_distances(light[3])) return CourseRefusal::numbers;
  if (has_one_depth(record, bounds)) return CourseRefusal::one_depth;
  return place_box(record.constants, stub.output, bounds, out.vertices.data(), record);
}

void convert_item_in_place(std::uint8_t *memory, std::uint32_t top, const CourseItemRead &item) noexcept {
  for (std::uint32_t v = 0; v < item.record.vertex_count; ++v) {
    std::memcpy(memory + ((top + v) & (kVu1Qwords - 1)) * 16u, item.vertices[v].position.data(), 12);
    std::memcpy(memory + ((top + 0x40u + v) & (kVu1Qwords - 1)) * 16u, item.vertices[v].uv.data(), 8);
  }
}

CoursePayload payload_after(const CourseRecord &record, const void *first) noexcept {
  const GpuCourseInput *inputs = static_cast<const GpuCourseInput *>(first);
  return {inputs, reinterpret_cast<const Qword *>(inputs + record.input_count())};
}

bool plausible(const CourseRecord &record) noexcept {
  return record.vertex_count >= 3 && record.vertex_count <= kMaxItemVertices && record.output <= 5 && record.lighting < kItemLightingCount &&
         record.normal_count <= kMaxItemVertices + 1;
}

LightBlock light_block_of(const CourseRecord &record, const CoursePayload &payload) noexcept {
  LightBlock block{};
  std::memcpy(block.data(), payload.light, record.light_qwords() * sizeof(Qword));
  return block;
}

LitVertex light_record_vertex(const CourseRecord &record, const CoursePayload &payload, const LightBlock &block, std::uint32_t v) noexcept {
  const GpuCourseInput &input = payload.inputs[v];
  const auto normal_at = [&](std::uint32_t n) {
    std::array<std::uint32_t, 3> lanes;
    std::memcpy(lanes.data(), reinterpret_cast<const std::uint8_t *>(payload.inputs + record.vertex_count) + n * sizeof lanes, sizeof lanes);
    return lanes;
  };
  LitVertex vertex;
  vertex.position = {input.position[0], input.position[1], input.position[2], 0u};
  for (std::size_t lane = 0; lane < 4; ++lane) vertex.colour[lane] = (input.rgba >> (8 * lane)) & 0xFFu;
  vertex.uv = input.uv;
  if (record.normal_count > v) {
    const auto n = normal_at(v);
    vertex.normal = {n[0], n[1], n[2], 0u};
  }
  if (record.normal_count > v + 1) {
    const auto n = normal_at(v + 1);
    vertex.next_normal = {n[0], n[1]};
  }
  light_vertex(static_cast<ItemLighting>(record.lighting), block, vertex);
  return vertex;
}

bool run_course_record(const CourseRecord &record, const CoursePayload &payload, CourseResult &result, std::string &error) {
  if (!plausible(record)) {
    error = "a damaged course record";
    return false;
  }
  std::array<CourseVertexInput, kMaxItemVertices> input;
  std::array<std::uint32_t, kMaxItemVertices> strips{};
  std::size_t strip_count = 0;
  const LightBlock block = light_block_of(record, payload);
  for (std::uint32_t v = 0; v < record.vertex_count; ++v) {
    const LitVertex vertex = light_record_vertex(record, payload, block, v);  // without lighting, the input itself
    input[v].position = payload.inputs[v].position;
    input[v].uv = vertex.uv;
    input[v].colour = vertex.colour;
    if (((record.strip_start[v / 32] >> (v % 32)) & 1u) != 0) ++strip_count;
    if (strip_count == 0) {
      error = "a course record without a first strip";
      return false;
    }
    ++strips[strip_count - 1];
  }
  CourseStub stub;
  stub.output = static_cast<CourseOutput>(record.output);
  return run_course_program(record.constants, stub, {input.data(), record.vertex_count}, {strips.data(), strip_count}, result, error);
}

RandomLitItem place_random_lit_item(std::uint32_t number, std::mt19937 &random, std::uint8_t *memory) {
  constexpr ItemLighting kLightings[] = {ItemLighting::nine_pow4,    ItemLighting::nine_pow8,     ItemLighting::nine_pow16,
                                         ItemLighting::sixteen_pow4, ItemLighting::sixteen_pow8,  ItemLighting::sixteen_pow16,
                                         ItemLighting::nine_linear,  ItemLighting::body,          ItemLighting::body_cube};
  const auto between = [&](int low, int high) { return static_cast<int>(random() % static_cast<unsigned>(high - low + 1)) + low; };
  const auto real = [&](float low, float high) {
    return std::bit_cast<std::uint32_t>(low + (high - low) * static_cast<float>(random() & 0xFFFFFFu) / 16777216.0f);
  };
  const auto lane = [&](int low, int high) { return (random() & 0x807FFFFFu) | static_cast<std::uint32_t>(between(low, high)) << 23; };
  const auto put = [&](std::uint32_t at, const Qword &q) { std::memcpy(memory + (at & (kVu1Qwords - 1)) * 16u, q.data(), 16); };

  RandomLitItem item;
  item.program.lighting = kLightings[number % 9];
  const bool body = normals_over_uv(item.program.lighting);
  const std::uint32_t conversion = (number / 9) % 3, numbers = (number / 27) % 4;  // 0, 1 game-like, 2 small, 3 any bits
  if (conversion != 0) {
    item.program.conversion = body ? ItemConversion::normal_over_uv : conversion == 1 ? ItemConversion::uv_and_normal : ItemConversion::uv;
  }
  const bool whole = item.program.conversion != ItemConversion::none;
  const bool whole_normals = whole && item.program.conversion != ItemConversion::uv;
  RandomCourseItem base = random_course_item((number / 108) % 6 + (whole ? 0u : 6u), random);  // the camera case
  item.stub = base.stub;
  item.stub.dispatches_itop = true;
  item.stub.kicks_state = false;
  item.top = between(0, 1) == 0 ? 0u : 0x1B3u;
  for (std::uint32_t at = 0; at < kVu1Qwords; ++at) put(at, {random(), random(), random(), random()});
  const std::uint32_t count = static_cast<std::uint32_t>(base.vertices.size());
  for (std::uint32_t v = 0; v < kMaxItemVertices; ++v) {
    const std::uint32_t table = v == 0 ? static_cast<std::uint32_t>(base.strips.size()) : v <= base.strips.size() ? 3 * (base.strips[v - 1] - 2) : random();
    Qword normal{real(-1, 1), real(-1, 1), real(-1, 1), random()};
    if (whole_normals) normal = {static_cast<std::uint32_t>(between(-128, 127)), static_cast<std::uint32_t>(between(-128, 127)), static_cast<std::uint32_t>(between(-128, 127)), random()};
    else if (numbers == 2) normal = {lane(40, 110), lane(40, 110), lane(40, 110), random()};
    else if (numbers == 3) normal = {lane(0, 254), lane(0, 254), lane(0, 254), random()};
    Qword second{0, 0, random(), table};
    if (v < count) {
      put(item.top + v, {base.vertices[v].position[0], base.vertices[v].position[1], base.vertices[v].position[2], random()});
      second[0] = base.vertices[v].uv[0], second[1] = base.vertices[v].uv[1];
    }
    if (body) second[0] = normal[0], second[1] = normal[1], second[2] = normal[2];
    put(item.top + 0x40u + v, second);
    put(item.top + 0x80u + v, body ? Qword{random() & 0xFFu, random() & 0xFFu, random() & 0xFFu, random() & 0xFFu} : normal);
  }
  put(item.top + 0xC0u, {0x8000u | count, 0x301E4000u, 0x412u, random()});
  for (std::uint32_t i = 0; i < 4; ++i) put(item.top + 0xC1u + i, base.constants.column[i]);
  put(item.top + 0xC5u, base.constants.scale);
  put(item.top + 0xC6u, base.constants.offset);
  put(item.top + 0xC7u, base.constants.limit);
  put(item.top + 0xC8u, base.constants.guard);
  for (std::uint32_t i = 0; i < 16; ++i) {
    Qword q = i < 3 || (i >= 8 && i < 11) ? Qword{real(-1, 1), real(-1, 1), real(-1, 1), real(-1, 1)} : Qword{real(-20, 200), real(-20, 200), real(-20, 200), real(0, 255)};
    if (numbers == 2) q = {lane(20, 130), lane(20, 130), lane(20, 130), lane(20, 130)};
    if (numbers == 3) q = {lane(0, 255), lane(0, 255), lane(0, 255), lane(0, 255)};
    if (body && i == 3) q = {real(-3000, 3000), real(-3000, 3000), real(-3000, 3000), q[3]};
    if (body && i == 3 && between(0, 3) == 0) std::memcpy(q.data(), memory + ((item.top + 1u) & (kVu1Qwords - 1)) * 16u, 12);  // on a vertex, when it is float
    put(item.top + kLightBlock + i, q);
  }
  return item;
}

void append_course_record(GpuCourseBatch &batch, const CourseRecord &record, const CoursePayload &payload, GpuCourseItem item) {
  item.vertex_count = record.vertex_count;
  item.program = record.output | 8u | record.lighting << 4;  // float input
  item.strip_start = record.strip_start;
  item.constants = batch.place_constants(record.constants);
  item.light = record.lighting != 0 ? batch.place_light(payload.light, record.light_qwords()) : 0u;
  item.first_vertex = static_cast<std::uint32_t>(batch.vertices.size());
  item.first_index = batch.index_places;
  batch.items.push_back(item);
  batch.index_places += 3u * (record.vertex_count - 2u);
  batch.vertices.insert(batch.vertices.end(), payload.inputs, payload.inputs + record.input_count());
}

CourseRecord record_of(const GpuCourseBatch &batch, const GpuCourseItem &item) noexcept {
  CourseRecord record;
  record.constants = batch.constants[item.constants];
  record.vertex_count = item.vertex_count;
  record.output = item.program & 7u;
  record.strip_start = item.strip_start;
  record.lighting = (item.program >> 4) & 15u;
  record.normal_count = normals_read(static_cast<ItemLighting>(record.lighting), item.vertex_count);
  return record;
}

CoursePayload payload_of(const GpuCourseBatch &batch, const GpuCourseItem &item) noexcept {
  return {&batch.vertices[item.first_vertex], reinterpret_cast<const Qword *>(&batch.constants[item.light])};
}

namespace {
struct Switches {
  bool track = false, cars = false;
};
const Switches &switches() {
  static const Switches parsed = [] {
    const auto on = [](const char *name) {
      const char *value = std::getenv(name);
      if (value == nullptr || std::strcmp(value, "0") == 0) return false;
      if (std::strcmp(value, "1") == 0) return true;
      std::fprintf(stderr, "[course] %s must be unset, 0 or 1: off\n", name);
      return false;
    };
    const Switches wanted{on("GT4_COREGS3_COURSE"), on("GT4_COREGS3_CARS")};
    if (!wanted.track && !wanted.cars) return wanted;
    for (const char *name : {"GT4_COREGS3_TAP", "GT4_COREGS3_VRAM", "GT4_COREGS3_GSSTREAM", "GT4_COREGS3_PASS_COST", "GT4_COREGS3_DROP_PASSES",
                             "GT4_CEILING_DROP_PATH1", "GT4_VU1_VERIFY"}) {
      const char *other = std::getenv(name);
      if (other == nullptr || *other == '\0' || std::strcmp(other, "0") == 0) continue;
      std::fprintf(stderr, "[course] off: %s needs every PATH1 packet\n", name);
      return Switches{};
    }
    const char *mode = std::getenv("GT4_COREGS3");
    if (mode != nullptr && std::strcmp(mode, "present") == 0) {
      std::fprintf(stderr, "[course] off: GT4_COREGS3=present reads the PATH1 packets\n");
      return Switches{};
    }
    if (wanted.track) std::fprintf(stderr, "[course] GT4_COREGS3_COURSE=1: the graphics card runs VU1's track program\n");
    if (wanted.cars) std::fprintf(stderr, "[course] GT4_COREGS3_CARS=1: the graphics card draws the items of VU1's other programs\n");
    return wanted;
  }();
  return parsed;
}
}  // namespace

bool track_requested() { return switches().track; }
bool cars_requested() { return switches().cars; }
bool course_requested() { return switches().track || switches().cars; }

namespace {
std::atomic<bool> g_consumer{false};
CourseWorkerCounters g_worker_counters;
}  // namespace

void set_course_consumer(bool ready) noexcept { g_consumer.store(ready, std::memory_order_release); }
bool course_consumer() noexcept { return g_consumer.load(std::memory_order_acquire); }
CourseWorkerCounters &course_worker_counters() noexcept { return g_worker_counters; }

void note_refused_fog(const CourseConstants &constants) {
  static std::array<std::array<std::uint32_t, 3>, 6> seen{};
  static std::size_t count = 0;
  const std::array<std::uint32_t, 3> fog{constants.offset[3], constants.scale[3], constants.limit[3]};
  if (count == seen.size() || std::find(seen.begin(), seen.begin() + static_cast<std::ptrdiff_t>(count), fog) != seen.begin() + static_cast<std::ptrdiff_t>(count)) return;
  seen[count++] = fog;
  std::fprintf(stderr, "[course] fog constants that keep the microcode: offset %g scale %g distance %g\n", static_cast<double>(std::bit_cast<float>(fog[0])),
               static_cast<double>(std::bit_cast<float>(fog[1])), static_cast<double>(std::bit_cast<float>(fog[2])));
}

void print_course_worker_report(std::FILE *out) {
  if (!course_requested()) return;
  const CourseWorkerCounters &c = g_worker_counters;
  const auto number = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
  const auto group = [&](const char *name, const auto &items_by, const auto &vertices_by) {
    std::uint64_t items = 0, vertices = 0;
    for (std::size_t i = 0; i < kCourseRefusalCount; ++i) items += items_by[i], vertices += vertices_by[i];
    std::fprintf(out, "[course] %s items %llu, vertices %llu\n", name, number(items), number(vertices));
    const auto share = [](std::uint64_t part, std::uint64_t whole) { return 100.0 * static_cast<double>(part) / static_cast<double>(whole); };
    for (std::size_t i = 0; i < kCourseRefusalCount; ++i) {
      if (items_by[i] == 0) continue;
      std::fprintf(out, "[course] %-5s %-22s items %llu (%.2f%%) vertices %llu (%.2f%%)\n", name, course_refusal_name(static_cast<CourseRefusal>(i)),
                   number(items_by[i]), share(items_by[i], items), number(vertices_by[i]), vertices != 0 ? share(vertices_by[i], vertices) : 0.0);
    }
  };
  group("track", c.items, c.vertices);
  group("car", c.car_items, c.car_vertices);
  std::fprintf(out, "[course] items that draw nothing %llu; state packets %llu\n", number(c.draws_nothing), number(c.state_packets));
  std::fprintf(out, "[course] car items lit on the graphics card %llu, vertices %llu; lit values computed for a later program %llu\n", number(c.lit_items),
               number(c.lit_vertices), number(c.settled_values));
  if (c.verified != 0)
    std::fprintf(out, "[course] verified %llu items against the microcode: %llu differ; register lanes filled with garbage %llu\n", number(c.verified),
                 number(c.verify_differences), number(c.poisoned_lanes));
}

}  // namespace gt4::coregs3::course
