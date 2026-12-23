// native_coregs3_vu1_lighting: coregs3_vu1_lighting.hpp on hand-made vertices whose results can be worked out on paper. No game
// data. The bit-for-bit comparison with the recompiled microcode is scripts/coregs3_bench/course_oracle/run.sh.
#include "coregs3_vu1_lighting.hpp"

#include <bit>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using namespace gt4::coregs3::course;

int g_failures = 0;
void check(bool ok, const char *what) {
  if (ok) return;
  std::printf("FAIL: %s\n", what);
  ++g_failures;
}

std::uint32_t bits(float value) { return std::bit_cast<std::uint32_t>(value); }
Qword floats(float x, float y, float z, float w) { return {bits(x), bits(y), bits(z), bits(w)}; }

// The light looks along the axes: lane j of the matrix product is the normal's lane j, and lane w is the sum of the three.
LightBlock axes() {
  LightBlock block{};
  block[0] = floats(1, 0, 0, 1), block[1] = floats(0, 1, 0, 1), block[2] = floats(0, 0, 1, 1);
  return block;
}

void test_entries() {
  const auto is = [](std::uint32_t entry, ItemConversion conversion, ItemLighting lighting) {
    ItemProgram program;
    return decode_item_program(entry, program) && program == ItemProgram{conversion, lighting};
  };
  check(is(0x0080, ItemConversion::uv, ItemLighting::none), "0x0080 is the track");
  check(is(0x00A0, ItemConversion::morph_bytes, ItemLighting::none) && is(0x00B0, ItemConversion::none, ItemLighting::none), "0x00A0 and 0x00B0");
  check(is(0x1058, ItemConversion::normal_over_uv, ItemLighting::body) && is(0x10A8, ItemConversion::none, ItemLighting::body), "the paint");
  check(is(0x1278, ItemConversion::normal_over_uv, ItemLighting::body_cube), "the paint with the cube map");
  check(is(0x0B08, ItemConversion::uv_and_normal, ItemLighting::nine_linear) && is(0x0250, ItemConversion::uv_and_normal, ItemLighting::nine_pow8) &&
            is(0x03D8, ItemConversion::uv_and_normal, ItemLighting::nine_pow16) && is(0x0920, ItemConversion::uv_and_normal, ItemLighting::sixteen_pow16),
        "lamps, glass and the like");
  check(is(0x14F8, ItemConversion::morph_bytes, ItemLighting::gain), "0x14F8");
  ItemProgram program;
  for (const std::uint32_t entry : {0x0000u, 0x0048u, 0x0078u, 0x00B8u, 0x1060u, 0x16A8u, 0x16F8u, 0x1810u, 0x1CE8u})
    check(!decode_item_program(entry, program), "a place that is no item program known here");
}

void test_directions() {
  LightBlock block = axes();
  block[3] = floats(10, 20, 30, 128);                                              // constant
  block[4] = floats(100, 0, 0, 0), block[5] = floats(0, 100, 0, 0);                // two plain directions
  block[6] = floats(0, 0, 256, 0), block[7] = floats(65536, 0, 0, 0);              // two raised ones
  block[8] = floats(255, 90, 255, 128);                                            // limit
  LitVertex vertex;
  vertex.normal = floats(0.5f, 0.75f, 0.5f, 77);
  light_vertex(ItemLighting::nine_linear, block, vertex);
  // 10 + 100 * 0.5 + 65536 * 1.75 is cut to 255; 20 + 75 = 95 is cut to 90; 30 + 256 * 0.5 = 158
  check(vertex.colour == Qword{255, 90, 158, 128}, "nine, linear");
  block[7] = floats(0, 0, 0, 0);
  light_vertex(ItemLighting::nine_pow4, block, vertex);
  check(vertex.colour == Qword{60, 90, 46, 128}, "nine, 4th power: 30 + 256 / 16");
  light_vertex(ItemLighting::nine_pow16, block, vertex);
  check(vertex.colour == Qword{60, 90, 30, 128}, "nine, 16th power: 30 + 256 / 65536");
  vertex.next_normal = {bits(8.0f), bits(16.0f)};
  light_vertex(ItemLighting::nine_pow8, block, vertex);
  // The slip: 8 joins lane x and 16 lane y before anything else, 24 lane w; lane y is at its limit already.
  check(vertex.colour == Qword{68, 90, 31, 128}, "nine, 8th power, with the next vertex's normal");
  vertex.normal = floats(-1, -1, -1, 0);
  light_vertex(ItemLighting::nine_linear, block, vertex);
  check(vertex.colour == Qword{10, 20, 30, 128}, "a light behind the surface adds nothing");

  LightBlock two = axes();
  two[3] = floats(1, 2, 3, 4);
  two[8] = two[0], two[9] = two[1], two[10] = two[2];
  two[4] = floats(16, 0, 0, 0), two[12] = floats(0, 16, 0, 0);
  two[15] = floats(255, 255, 255, 255);
  vertex.normal = floats(0.5f, 0.5f, 0, 0);
  light_vertex(ItemLighting::sixteen_pow4, two, vertex);
  check(vertex.colour == Qword{9, 3, 3, 4}, "sixteen: 1 + 16 / 2, and 2 + 16 / 16");
}

void test_body() {
  LightBlock block = axes();
  block[3] = floats(0, 0, -4, 0);          // the point the light comes from
  block[4] = floats(0.5f, 0.5f, 0.5f, 1);  // always
  block[5] = floats(-1, -0.5f, 0, 0);      // facing the point
  LitVertex vertex;                        // straight ahead of the point, looking back at it
  vertex.normal = floats(0, 0, -1, 0);
  vertex.colour = {100, 100, 100, 64};
  light_vertex(ItemLighting::body, block, vertex);
  // d.n = -4, |d| = 4: factor 0.5 + 1, 0.5 + 0.5, 0.5. The mirrored direction is (0, 0, -4), W = -z + z = 0.
  check(vertex.colour == Qword{150, 100, 50, 64}, "the paint's light");
  check(vertex.uv == std::array<std::uint32_t, 2>{bits(0.5f), bits(0.5f)}, "the pole of the sphere map");
  vertex.normal = floats(0, 0, 1, 0);
  vertex.colour = {100, 100, 100, 64};
  light_vertex(ItemLighting::body, block, vertex);
  check(vertex.colour == Qword{50, 50, 50, 64}, "a surface that looks away keeps the constant part");

  // Cube map: scales 1, offsets 0. The normal is across, so the direction is d itself.
  block[0][3] = block[2][3] = bits(1.0f), block[1][3] = block[3][3] = 0;
  const auto cube = [&](float x, float y, float z) {
    vertex.position = floats(x, y, z - 4, 0);
    vertex.normal = floats(0, 0, 0, 0);
    light_vertex(ItemLighting::body_cube, block, vertex);
    return vertex.uv;
  };
  check(cube(4, 0, 0) == std::array<std::uint32_t, 2>{bits(0.0f), bits(0.0f)}, "side 0, +x");
  check(cube(0, 0, 4) == std::array<std::uint32_t, 2>{bits(2.0f), bits(0.0f)}, "side 2, +z");
  check(cube(-4, 0, 0) == std::array<std::uint32_t, 2>{bits(4.0f), bits(0.0f)}, "side 4, -x");
  check(cube(0, 0, -4) == std::array<std::uint32_t, 2>{bits(6.0f), bits(0.0f)}, "side 6, -z");
  check(cube(0, 4, 0)[1] == bits(3.0f), "the height y^3 + 2 y at the top");
}

void test_other_routines() {
  LightBlock block{};
  block[0] = floats(2, 1, 0.5f, 1), block[1] = floats(255, 255, 255, 100), block[2] = floats(-10, 0, 1, 0);
  LitVertex vertex;
  vertex.colour = {100, 200, 50, 128};
  light_vertex(ItemLighting::gain, block, vertex);
  check(vertex.colour == Qword{190, 200, 26, 100}, "gain, bias and limit");

  LightBlock plane{};
  plane[0] = floats(1, 0, 0, 0), plane[1] = floats(0, 2, 0, 0), plane[2] = floats(0, 0, 0, 0), plane[3] = floats(0.5f, -1, 0, 0);
  plane[4] = floats(9, 8, 7, 6);
  vertex.position = floats(3, 4, 5, 0);
  light_vertex(ItemLighting::plane_texture, plane, vertex);
  check(vertex.colour == Qword{9, 8, 7, 6} && vertex.uv == std::array<std::uint32_t, 2>{bits(3.5f), bits(7.0f)}, "the planar coordinate");

  check(reciprocal_length(floats(3, 0, 4, 9)) == bits(1.0f / 5.0f), "ERLENG");
  check(reciprocal_length(floats(0, 0, 0, 0)) == bits(3.4e38f), "ERLENG of nothing");
  check(reciprocal_root(bits(0.5f), bits(4.0f)) == bits(0.25f) && reciprocal_root(bits(1.0f), 0) == 0x7FFFFFFFu, "RSQRT");
}

// The whole program in memory: conversion, lighting, and what stays untouched.
void test_memory() {
  std::vector<std::uint8_t> memory(16384, 0x33);
  const std::uint32_t top = 0x1B3;
  const auto put = [&](std::uint32_t at, const Qword &q) { std::memcpy(memory.data() + ((top + at) & 1023u) * 16u, q.data(), 16); };
  const auto get = [&](std::uint32_t at) {
    Qword q;
    std::memcpy(q.data(), memory.data() + ((top + at) & 1023u) * 16u, 16);
    return q;
  };
  LightBlock block = axes();
  block[4] = floats(200, 0, 0, 0), block[8] = floats(255, 255, 255, 255);
  for (std::uint32_t i = 0; i < 9; ++i) put(kLightBlock + i, block[i]);
  put(0xC0, {0x8002u, 0, 0, 0});
  for (std::uint32_t v = 0; v < 3; ++v) {
    put(v, {7, static_cast<std::uint32_t>(-7), v, 1234});
    put(0x40 + v, {4096, 2048, 55, 66});
    put(0x80 + v, {127, 0, 0, 99});
  }
  ItemProgram program;
  check(decode_item_program(0x0B08, program), "0x0B08");
  run_item_program(program, memory.data(), top);
  check(get(1) == Qword{bits(7.0f), bits(-7.0f), bits(1.0f), 1234}, "a position in place, lane w kept");
  check(get(0x41) == Qword{bits(1.0f), bits(0.5f), 55, 66}, "a coordinate in place, the strip table kept");
  check(get(0x81) == Qword{200, 0, 0, 0}, "a colour over the normal");
  check(get(2)[0] == 7 && get(0x82) == Qword{127, 0, 0, 99}, "nothing beyond the item");
}

}  // namespace

int main() {
  test_entries();
  test_directions();
  test_body();
  test_other_routines();
  test_memory();
  std::printf(g_failures == 0 ? "native_coregs3_vu1_lighting: all checks passed\n" : "native_coregs3_vu1_lighting: %d failures\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
