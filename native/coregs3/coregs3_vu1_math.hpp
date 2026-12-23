// TASK-090 CoreGS 3.0: VU1 arithmetic as this project's recompiled microcode computes it, for the CPU references of its programs
// (coregs3_course_program.cpp, coregs3_vu1_lighting.cpp). Exact for the recompiler, not a claim about a real PS2.
//
// IEEE single, round to nearest; a denormal is zero, infinity and NaN are the largest finite value, signs are kept.
// A `float` here has already been through `normal`, so ordinary comparisons are the VU's MAX, MINI and CLIP.
#pragma once

#include "coregs3_course_program.hpp"

#include <bit>
#include <cmath>
#include <cstdint>

// Every product must be rounded before it is added, as VU1's MADD does in this project's model.
#pragma clang fp contract(off)

namespace gt4::coregs3::course::vu {

inline constexpr std::uint32_t kSignBit = 0x80000000u;
inline constexpr std::uint32_t kExponentBits = 0x7F800000u;
inline constexpr std::uint32_t kLargest = 0x7F7FFFFFu;

inline float normal(std::uint32_t bits) {
  const std::uint32_t exponent = bits & kExponentBits;
  if (exponent == 0) bits &= kSignBit;
  else if (exponent == kExponentBits) bits = (bits & kSignBit) | kLargest;
  return std::bit_cast<float>(bits);
}
inline float normal(float value) { return normal(std::bit_cast<std::uint32_t>(value)); }

inline float add(float a, float b) { return normal(a + b); }
inline float subtract(float a, float b) { return normal(a - b); }
inline float multiply(float a, float b) { return normal(a * b); }
inline float minimum(float a, float b) { return a <= b ? a : b; }

// DIV 1, w: the quotient is computed in double and cut, not rounded, to single. 1/0 is the largest value.
inline float reciprocal(float w) {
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
inline std::uint32_t to_fixed(float value, float scale) {
  const float scaled = value * scale;
  if (scaled >= 2147483648.0f) return 0x7FFFFFFFu;
  if (scaled < -2147483648.0f) return 0x80000000u;
  return static_cast<std::uint32_t>(static_cast<std::int32_t>(scaled));
}

// ITOF: the project's model cuts toward zero where the host would round a large integer up.
inline float from_integer(std::int32_t value) {
  float result = static_cast<float>(value);
  const double exact = value;
  if (std::fabs(static_cast<double>(result)) > std::fabs(exact)) result = std::nextafterf(result, 0.0f);
  return result;
}

struct Vec4 {
  float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
};

inline Vec4 load(const Qword &bits) { return {normal(bits[0]), normal(bits[1]), normal(bits[2]), normal(bits[3])}; }
inline Vec4 add(const Vec4 &a, const Vec4 &b) { return {add(a.x, b.x), add(a.y, b.y), add(a.z, b.z), add(a.w, b.w)}; }
inline Vec4 subtract(const Vec4 &a, const Vec4 &b) {
  return {subtract(a.x, b.x), subtract(a.y, b.y), subtract(a.z, b.z), subtract(a.w, b.w)};
}
inline Vec4 multiply(const Vec4 &a, const Vec4 &b) {
  return {multiply(a.x, b.x), multiply(a.y, b.y), multiply(a.z, b.z), multiply(a.w, b.w)};
}
inline Vec4 multiply(const Vec4 &a, float b) { return multiply(a, Vec4{b, b, b, b}); }
inline Vec4 minimum(const Vec4 &a, const Vec4 &b) {
  return {minimum(a.x, b.x), minimum(a.y, b.y), minimum(a.z, b.z), minimum(a.w, b.w)};
}

}  // namespace gt4::coregs3::course::vu
