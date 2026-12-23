// TASK-090 step 4: a CPU reference of the VU1 programs that light an item before an output loop draws it: the cars, their
// environment map, lamps and glass. The addresses are byte addresses of the VU1 microcode image (docs/VU1-MICROCODE-SOURCE.md).
//
// A dispatching stub (0x1CE8 on) jumps to ITOP * 8. That program works on the item in place and returns to one of the six output
// loops of coregs3_course_program.hpp, which then find what the track's items hold: float positions, float UVs and a colour. It
// has two halves, and the ITOP picks one of each:
//   * a conversion (ItemConversion), five of them, which every lighting routine offers 0x10 bytes apart;
//   * a lighting routine (ItemLighting), 0x50 bytes after its first entry.
// So 0x0080 is the conversion 0x1810 without lighting, the track; 0x1058 is 0x1908 and the car body's routine at 0x10A8.
//
// Item memory from TOP: 0x00 positions, 0x40 UVs or normals, 0x80 colours or normals, 0xC0 the GIF tag, 0xC9..0xD8 the light
// block. Not covered: the routine at 0x16F8, which takes its scale from a table and writes outside the three channels.
#pragma once

#include "coregs3_course_program.hpp"

#include <array>
#include <cstdint>

namespace gt4::coregs3::course {

enum class ItemConversion : std::uint8_t {
  none = 0,           // the routine is entered directly
  normal_over_uv,     // 0x1908: positions ITOF0, normals at 0x40 ITOF0 / 127
  uv_and_normal,      // 0x1878: positions ITOF0, UVs ITOF12, normals at 0x80 ITOF0 / 127
  uv,                 // 0x1810: positions ITOF0, UVs ITOF12
  morph,              // 0x1990: two float keys 0x20 apart, blended by the factor at 0xF2.w
  morph_bytes,        // 0x1A38: the same with integer colours
};

enum class ItemLighting : std::uint8_t {
  none = 0,       // 0x00B0
  nine_pow4,      // 0x0118: four directions, two of them to the 4th power; nine qwords
  nine_pow8,      // 0x0290: ... to the 8th, with a slip of the microcode that adds the next vertex's normal
  nine_pow16,     // 0x0418: ... to the 16th
  sixteen_pow4,   // 0x05B0: eight directions, four of them to the 4th power; sixteen qwords
  sixteen_pow8,   // 0x0788
  sixteen_pow16,  // 0x0960
  nine_linear,    // 0x0B48: four directions, no power
  mirror_pow8,    // 0x0CA8: the mirrored view direction to the 8th power, alpha 128
  mirror_pow16,   // 0x0EA0
  body,           // 0x10A8: a point light on the vertex colour, and a sphere-map coordinate
  body_cube,      // 0x12C8: the same light, and a coordinate on the four sides of a cube map
  gain,           // 0x1508: colour * gain + bias, clamped
  plane_texture,  // 0x1608: one colour, and a planar coordinate of the position
};
inline constexpr std::size_t kItemLightingCount = 14;
const char *item_lighting_name(ItemLighting lighting) noexcept;
std::uint32_t light_block_qwords(ItemLighting lighting) noexcept;  // read from TOP+0xC9
bool reads_normals(ItemLighting lighting) noexcept;
bool normals_over_uv(ItemLighting lighting) noexcept;  // at 0x40, else at 0x80
bool writes_uv(ItemLighting lighting) noexcept;
// The routines shaders/coregs3_course.comp has. The others either do little per vertex (gain) or are rare; the microcode runs them.
bool lights_on_graphics_card(ItemLighting lighting) noexcept;
// How many normals an item of `vertices` vertices needs for that.
std::uint32_t normals_read(ItemLighting lighting, std::uint32_t vertices) noexcept;

struct ItemProgram {
  ItemConversion conversion = ItemConversion::none;
  ItemLighting lighting = ItemLighting::none;
  bool operator==(const ItemProgram &) const = default;
};
// Reads ITOP * 8. False for a place that is not one of the entries above.
bool decode_item_program(std::uint32_t entry, ItemProgram &program) noexcept;

inline constexpr std::uint32_t kLightBlock = 0xC9u;
using LightBlock = std::array<Qword, 16>;

// What a lighting routine reads and writes for one vertex, as raw lanes.
struct LitVertex {
  Qword position{}, normal{}, colour{};
  std::array<std::uint32_t, 2> next_normal{};  // lanes x and y of the qword after the normal, nine_pow8 only
  std::array<std::uint32_t, 2> uv{};           // written by body, body_cube and plane_texture
};
void light_vertex(ItemLighting lighting, const LightBlock &block, LitVertex &vertex) noexcept;

// The whole program on an item in VU1 memory (16 KiB), exactly as the microcode leaves its three channels.
void run_item_program(const ItemProgram &program, std::uint8_t *memory, std::uint32_t top) noexcept;

// 1 / |v| of ERLENG and a / sqrt(b) of RSQRT, for the tests of the shader's integer versions.
std::uint32_t reciprocal_length(const Qword &v) noexcept;
std::uint32_t reciprocal_root(std::uint32_t numerator, std::uint32_t square) noexcept;

}  // namespace gt4::coregs3::course
