// TASK-090 CoreGS 3.0: a CPU reference of the VU1 program that draws the race track (ITOP dispatch 0x0080).
//
// It answers one question exactly: which three GIF qwords (ST+Q, RGBA, XYZF2 with fog and ADC) does VU1 emit for each
// vertex of an item, and which extra polygons does its clipper emit? It is the specification of the later vertex shader.
// The addresses in the comments are byte addresses of the VU1 microcode image (docs/VU1-MICROCODE-SOURCE.md).
//
// The program has two halves:
//   * 0x0080 -> 0x1810 converts the item in place: positions with ITOF0 (integer lanes), UVs with ITOF12 (/ 4096), and
//     returns to 0x00B0, which jumps to the output loop the MSCAL stub put in vi15. The stubs at 0x1B08 skip this half
//     and the ITOP: their items already hold floats;
//   * one of six output loops (CourseOutput) transforms, projects, fogs, culls and kicks. The stub chooses it, not the
//     ITOP, so the same track program draws two-sided and one-sided surfaces, with or without the clipper.
//
// Item memory, in qwords from TOP: 0x00 positions, 0x40 UVs (lanes x, y) and the strip table (lane w), 0x80 colours,
// 0xC0 the GIF tag (0x8000 | vertex count in lane x), 0xC1..0xC8 the constants below, 0xD9 a state packet, 0xF2 output.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gt4::coregs3::course {

using Qword = std::array<std::uint32_t, 4>;  // lanes x, y, z, w as raw bits

// The registers the routine at 0x0000 loads from TOP+0xC1..0xC8. They stay in VU1 until the next item whose stub loads
// them again, so consecutive items share them. Raw float bits.
struct CourseConstants {
  std::array<Qword, 4> column{};  // vf28..vf31: model to clip space; x, y, z columns and translation
  Qword scale{};                  // vf25: viewport scale; w = the fog range
  Qword offset{};                 // vf26: viewport centre; w = the fog of an infinitely far vertex
  Qword limit{};                  // vf24: upper bound of the clip position before the divide; w = the fog distance
  Qword guard{};                  // vf23: clip position scale of the guard-band test
  bool operator==(const CourseConstants &) const = default;
};

// The output loop, in the order of the MSCAL stubs at 0x1B08 and at 0x1CE8.
enum class CourseOutput : std::uint8_t {
  two_sided = 0,          // 0x1EC8: no clip test, no facing test
  keep_positive = 1,      // 0x2058: facing test only
  keep_negative = 2,      // 0x2070: facing test only, the other side
  clip_two_sided = 3,     // 0x2300: frustum test and clipper
  clip_keep_positive = 4, // 0x27A8: frustum test, clipper and facing test
  clip_keep_negative = 5, // 0x2AD8: as above, the other side
};
const char *course_output_name(CourseOutput output) noexcept;

struct CourseStub {
  CourseOutput output = CourseOutput::two_sided;
  bool dispatches_itop = false;  // the program at ITOP * 8 runs first (0x0080 for the track); else the input is float
  bool loads_constants = false;  // the stub calls 0x0000 first
  bool kicks_state = false;      // the packet at TOP+0xD9 is kicked before the geometry
};
// Reads a VIF MSCAL entry (byte address). False when it is not one of the twelve direct stubs at 0x1B08..0x1CC0, one of
// the twelve dispatching stubs at 0x1CE8..0x1EA0, or their second entries, eight bytes later, which keep the constants.
bool decode_course_stub(std::uint32_t entry, CourseStub &stub) noexcept;

// The raw 32-bit lanes the VIF left in the item memory: integers before 0x1810, float bits after it.
struct CourseVertexInput {
  std::array<std::uint32_t, 3> position{};  // TOP+0x00
  std::array<std::uint32_t, 2> uv{};        // TOP+0x40, 1/4096 units as integers
  Qword colour{};                           // TOP+0x80; the strip copies the lanes unchanged
};
// What 0x1810 does to one vertex, in place: ITOF0 on the position, ITOF12 on the UV.
void convert_course_input(CourseVertexInput &vertex) noexcept;

// Why a strip vertex carries the ADC bit (the GS then draws no triangle that ends at it).
enum class CourseCull : std::uint8_t {
  drawn = 0,
  strip_start,  // one of the first two vertices of a strip
  outside,      // the three vertices are beyond the same frustum plane
  clipped,      // the triangle left the guard band: the clipper emitted it separately, or removed it
  facing,       // the facing test
};
inline constexpr std::size_t kCourseCullCount = 5;
const char *course_cull_name(CourseCull cull) noexcept;

// One vertex as VU1 stores it: the three qwords of a PACKED STQ, RGBAQ, XYZF2 loop.
struct CourseVertex {
  Qword stq{};
  Qword rgba{};
  Qword xyzf{};
  CourseCull cull = CourseCull::drawn;

  std::uint32_t x() const { return xyzf[0] & 0xFFFFu; }            // 12.4
  std::uint32_t y() const { return xyzf[1] & 0xFFFFu; }            // 12.4
  std::uint32_t z() const { return (xyzf[2] >> 4) & 0xFFFFFFu; }   // 24 bits
  std::uint32_t fog() const { return (xyzf[3] >> 4) & 0xFFu; }     // 255 = no fog
  bool adc() const { return ((xyzf[3] >> 15) & 1u) != 0; }
};

struct CourseResult {
  std::vector<CourseVertex> strip;                  // one per input vertex, in input order
  std::vector<std::vector<CourseVertex>> polygons;  // the clipper's strips, kicked before the item's own
};

// Runs the item's program; a stub that dispatches is taken to dispatch to 0x0080.
// `strip_lengths` are vertex counts (table byte / 3 + 2) and must cover `vertices`; every strip has at least three.
bool run_course_program(const CourseConstants &constants, const CourseStub &stub,
                        std::span<const CourseVertexInput> vertices, std::span<const std::uint32_t> strip_lengths,
                        CourseResult &result, std::string &error);

}  // namespace gt4::coregs3::course
