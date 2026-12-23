#include "coregs3_vu1_lighting.hpp"

#include "coregs3_vu1_math.hpp"

#include <cstring>

#pragma clang fp contract(off)

namespace gt4::coregs3::course {
namespace {

using namespace vu;

constexpr std::uint32_t kQwords = 1024;
constexpr float kOneOver127 = std::bit_cast<float>(0x3C010204u);  // the LOI of 0x18A8 and 0x1928

Qword read(const std::uint8_t *memory, std::uint32_t at) {
  Qword q;
  std::memcpy(q.data(), memory + (at & (kQwords - 1)) * 16u, 16);
  return q;
}
void write(std::uint8_t *memory, std::uint32_t at, const Qword &q, std::size_t lanes) {
  std::memcpy(memory + (at & (kQwords - 1)) * 16u, q.data(), 4 * lanes);
}

float maximum(float a, float b) { return a >= b ? a : b; }
Vec4 maximum(const Vec4 &a, float b) { return {maximum(a.x, b), maximum(a.y, b), maximum(a.z, b), maximum(a.w, b)}; }
Vec4 square(const Vec4 &a) { return multiply(a, a); }
// (a0 * v.x + a1 * v.y) + a2 * v.z, the matrix product every routine starts with.
Vec4 combine(const Vec4 &a0, const Vec4 &a1, const Vec4 &a2, const Vec4 &v) {
  return add(add(multiply(a0, v.x), multiply(a1, v.y)), multiply(a2, v.z));
}
Vec4 from_integers(const Qword &q) {
  return {from_integer(static_cast<std::int32_t>(q[0])), from_integer(static_cast<std::int32_t>(q[1])),
          from_integer(static_cast<std::int32_t>(q[2])), from_integer(static_cast<std::int32_t>(q[3]))};
}
Qword to_integers(const Vec4 &v) { return {to_fixed(v.x, 1.0f), to_fixed(v.y, 1.0f), to_fixed(v.z, 1.0f), to_fixed(v.w, 1.0f)}; }
Qword bits_of(const Vec4 &v) {
  return {std::bit_cast<std::uint32_t>(v.x), std::bit_cast<std::uint32_t>(v.y), std::bit_cast<std::uint32_t>(v.z),
          std::bit_cast<std::uint32_t>(v.w)};
}

// A double cut, not rounded, to single, as fp::from_double does for DIV and RSQRT.
std::uint32_t cut_to_single(double value) {
  const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
  const std::uint32_t sign = static_cast<std::uint32_t>(bits >> 32) & kSignBit;
  const int exponent = static_cast<int>((bits >> 52) & 0x7FFu) - 1023 + 127;
  if (exponent <= 0) return sign;
  if (exponent >= 255) return sign | kLargest;
  return sign | static_cast<std::uint32_t>(exponent) << 23 | (static_cast<std::uint32_t>(bits >> 29) & 0x7FFFFFu);
}

// DIV: a zero divisor gives the largest value with the quotient's sign.
float divide(float a, float b) {
  const std::uint32_t sign = (std::bit_cast<std::uint32_t>(a) ^ std::bit_cast<std::uint32_t>(b)) & kSignBit;
  if (b == 0.0f) return normal(sign | kLargest);
  if (a == 0.0f) return normal(sign);
  return normal(cut_to_single(static_cast<double>(a) / static_cast<double>(b)));
}

// ---- The routines --------------------------------------------------------------------------------------------------

// Light the vertex with `first` directions at full strength and `second` ones raised to a power: the constant colour, then one
// term per direction, each step rounded, clamped to 0..limit and cut to an integer.
struct Sum {
  Vec4 value;
  void add_terms(const Vec4 *colours, const Vec4 &strength) {
    value = vu::add(value, multiply(colours[0], strength.x));
    value = vu::add(value, multiply(colours[1], strength.y));
    value = vu::add(value, multiply(colours[2], strength.z));
    value = vu::add(value, multiply(colours[3], strength.w));
  }
  Qword clamped(const Vec4 &limit) const { return to_integers(minimum(maximum(value, 0.0f), limit)); }
};

Vec4 raised(Vec4 v, int squarings) {
  for (; squarings > 0; --squarings) v = square(v);
  return v;
}

// 0x0118, 0x0290, 0x0418, 0x0B48: matrix 0xC9..0xCB, colours 0xCC..0xD0, limit 0xD1.
void light_nine(const Vec4 *k, int squarings, bool slip, LitVertex &vertex) {
  const Vec4 strength = maximum(combine(k[0], k[1], k[2], load(vertex.normal)), 0.0f);
  const Vec4 power = raised(strength, squarings);
  Sum sum{k[3]};
  if (slip) {  // 0x0310 and 0x0368 add the constant colour to an accumulator that still holds the next vertex's product
    const Vec4 left = vu::add(multiply(k[0], normal(vertex.next_normal[0])), multiply(k[1], normal(vertex.next_normal[1])));
    sum.value = vu::add(left, k[3]);
  }
  sum.add_terms(k + 4, {strength.x, strength.y, power.z, power.w});
  vertex.colour = sum.clamped(k[8]);
}

// 0x05B0, 0x0788, 0x0960: a second matrix at 0xD1..0xD3 with the colours 0xD4..0xD7, limit 0xD8.
void light_sixteen(const Vec4 *k, int squarings, LitVertex &vertex) {
  const Vec4 n = load(vertex.normal);
  Sum sum{k[3]};
  sum.add_terms(k + 4, maximum(combine(k[0], k[1], k[2], n), 0.0f));
  sum.add_terms(k + 11, raised(maximum(combine(k[8], k[9], k[10], n), 0.0f), squarings));
  vertex.colour = sum.clamped(k[15]);
}

// 0x0CA8, 0x0EA0: the direction from the point 0xCC mirrored on the normal, through the matrix, colour 0xCD.
void light_mirror(const Vec4 *k, int squarings, LitVertex &vertex) {
  const Vec4 d = subtract(load(vertex.position), k[3]), n = load(vertex.normal);
  const Vec4 length = multiply(d, d), product = multiply(d, n), twice = vu::add(product, product);
  const float square_length = vu::add(vu::add(length.x, length.y), length.z);
  Vec4 mirrored = subtract(d, multiply(n, twice.x));
  mirrored = subtract(mirrored, multiply(n, twice.y));
  mirrored = subtract(mirrored, multiply(n, twice.z));
  const float q = normal(reciprocal_root(0x3F800000u, std::bit_cast<std::uint32_t>(square_length)));
  // 0x0D38 scales the direction before the matrix, 0x0F48 after it, and the rounding tells them apart.
  const Vec4 seen = maximum(squarings == 3 ? combine(k[0], k[1], k[2], multiply(mirrored, q)) : multiply(combine(k[0], k[1], k[2], mirrored), q), 0.0f);
  const Vec4 colour = multiply(k[4], raised(seen, squarings).x);
  vertex.colour = {to_fixed(colour.x, 1.0f), to_fixed(colour.y, 1.0f), to_fixed(colour.z, 1.0f), 128u};
}

// The part 0x10A8 and 0x12C8 share. `mirrored` is the direction from the point 0xCC mirrored on the normal, in the space of the
// matrix 0xC9..0xCB; the colour is C * (0xCD + 0xCE * min(d.n, 0) / |d|).
struct Body {
  Vec4 mirrored;
  float over_length;
};
Body light_body_colour(const Vec4 *k, LitVertex &vertex) {
  const Vec4 d = subtract(load(vertex.position), k[3]), n = load(vertex.normal);
  const Vec4 product = multiply(d, n);
  const float along = vu::add(vu::add(product.x, product.y), product.z);
  const float over_length = normal(reciprocal_length(bits_of(d)));
  const Vec4 step = multiply(n, along);
  const Vec4 mirrored = combine(k[0], k[1], k[2], subtract(subtract(d, step), step));
  const float facing = multiply(minimum(along, 0.0f), over_length);
  vertex.colour = to_integers(multiply(from_integers(vertex.colour), vu::add(k[4], multiply(k[5], facing))));
  return {mirrored, over_length};
}

// 0x1130..0x1240: a sphere map: W = V / |d| + (0, 0, 1), (S, T) = (0.5 + W.x h, 0.5 - W.y h) with h = 0.5 / |W|.
void light_body(const Vec4 *k, LitVertex &vertex) {
  const Body body = light_body_colour(k, vertex);
  Vec4 w = multiply(body.mirrored, body.over_length);
  w.z = vu::add(w.z, 1.0f);
  const Vec4 squares = multiply(w, w);
  const float q = normal(reciprocal_root(0x3F000000u, std::bit_cast<std::uint32_t>(vu::add(vu::add(squares.x, squares.y), squares.z))));
  vertex.uv = {std::bit_cast<std::uint32_t>(vu::add(multiply(w.x, q), 0.5f)), std::bit_cast<std::uint32_t>(subtract(0.5f, multiply(w.y, q)))};
}

// 0x1388..0x1460: the side of the cube the direction points to gives S = side + a / b, its height T = y^3 + 2 y; both go through
// the scales and offsets in lane w of 0xC9..0xCC.
void light_body_cube(const Vec4 *k, LitVertex &vertex) {
  const Body body = light_body_colour(k, vertex);
  const Vec4 &v = body.mirrored;
  const auto negative = [](float value) { return (std::bit_cast<std::uint32_t>(value) & kSignBit) != 0; };
  const bool below = negative(subtract(v.x, v.z)), left = negative(vu::add(v.x, v.z));
  const float side = below ? (left ? 4.0f : 2.0f) : (left ? 6.0f : 0.0f);
  // Sides 0 and 4 look along x, 2 and 6 along z (0x13C0, 0x1478, 0x1498, 0x14A8).
  const bool along_x = below == left;
  const float a = along_x ? vu::add(0.0f, v.z) : subtract(0.0f, v.x), b = vu::add(0.0f, along_x ? v.x : v.z);
  const float y = multiply(body.over_length, v.y);
  const float s = vu::add(vu::add(0.0f, side), divide(a, b));
  const float t = vu::add(multiply(multiply(y, y), y), vu::add(y, y));
  const auto place = [](float offset, float scale, float value) {
    return std::bit_cast<std::uint32_t>(vu::add(vu::add(0.0f, offset), multiply(vu::add(0.0f, scale), value)));
  };
  vertex.uv = {place(k[1].w, k[0].w, s), place(k[3].w, k[2].w, t)};
}

constexpr std::array<const char *, kItemLightingCount> kNames = {
    "none",        "nine, 4th power",  "nine, 8th power",   "nine, 16th power", "sixteen, 4th power", "sixteen, 8th power", "sixteen, 16th power",
    "nine, linear", "mirror, 8th power", "mirror, 16th power", "body",            "body, cube map",     "gain",               "plane texture"};
// Where each routine starts; its five converting entries are 0x50 to 0x10 before it.
constexpr std::array<std::uint32_t, kItemLightingCount> kRoutine = {0x00B0, 0x0118, 0x0290, 0x0418, 0x05B0, 0x0788, 0x0960,
                                                                    0x0B48, 0x0CA8, 0x0EA0, 0x10A8, 0x12C8, 0x1508, 0x1608};

}  // namespace

const char *item_lighting_name(ItemLighting lighting) noexcept { return kNames[static_cast<std::size_t>(lighting)]; }

std::uint32_t light_block_qwords(ItemLighting lighting) noexcept {
  switch (lighting) {
  case ItemLighting::none: return 0;
  case ItemLighting::sixteen_pow4:
  case ItemLighting::sixteen_pow8:
  case ItemLighting::sixteen_pow16: return 16;
  case ItemLighting::mirror_pow8:
  case ItemLighting::mirror_pow16:
  case ItemLighting::plane_texture: return 5;
  case ItemLighting::body:
  case ItemLighting::body_cube: return 6;
  case ItemLighting::gain: return 3;
  default: return 9;
  }
}
bool normals_over_uv(ItemLighting lighting) noexcept { return lighting == ItemLighting::body || lighting == ItemLighting::body_cube; }
bool reads_normals(ItemLighting lighting) noexcept {
  return lighting != ItemLighting::none && lighting != ItemLighting::gain && lighting != ItemLighting::plane_texture;
}
bool writes_uv(ItemLighting lighting) noexcept { return normals_over_uv(lighting) || lighting == ItemLighting::plane_texture; }

bool lights_on_graphics_card(ItemLighting lighting) noexcept {
  return lighting != ItemLighting::none && (lighting <= ItemLighting::nine_linear || normals_over_uv(lighting));
}
std::uint32_t normals_read(ItemLighting lighting, std::uint32_t vertices) noexcept {
  if (!lights_on_graphics_card(lighting)) return 0;
  return lighting == ItemLighting::nine_pow8 ? vertices + 1 : vertices;
}

bool decode_item_program(std::uint32_t entry, ItemProgram &program) noexcept {
  for (std::size_t i = 0; i < kRoutine.size(); ++i) {
    if (entry > kRoutine[i] || entry + 0x50u < kRoutine[i] || (entry & 0xFu) != (kRoutine[i] & 0xFu)) continue;
    constexpr ItemConversion kOrder[6] = {ItemConversion::none,  ItemConversion::morph_bytes,   ItemConversion::morph,
                                          ItemConversion::uv,    ItemConversion::uv_and_normal, ItemConversion::normal_over_uv};
    program = {kOrder[(kRoutine[i] - entry) / 0x10u], static_cast<ItemLighting>(i)};
    return true;
  }
  return false;
}

std::uint32_t reciprocal_length(const Qword &v) noexcept {
  // efu(0x73) of the donor's vu_ops.hpp: plain single arithmetic, denormals and infinities included.
  const float x = normal(v[0]), y = normal(v[1]), z = normal(v[2]);
  const float sum = x * x + y * y + z * z;
  return std::bit_cast<std::uint32_t>(sum != 0.0f ? 1.0f / std::sqrt(sum) : 3.4e38f);
}

std::uint32_t reciprocal_root(std::uint32_t numerator, std::uint32_t square) noexcept {
  const float a = normal(numerator), b = std::fabs(normal(square));
  const std::uint32_t sign = std::bit_cast<std::uint32_t>(a) & kSignBit;
  if (b == 0.0f) return sign | 0x7FFFFFFFu;
  if (a == 0.0f) return sign;
  return cut_to_single(static_cast<double>(a) / std::sqrt(static_cast<double>(b)));
}

void light_vertex(ItemLighting lighting, const LightBlock &block, LitVertex &vertex) noexcept {
  std::array<Vec4, 16> k;
  for (std::size_t i = 0; i < k.size(); ++i) k[i] = load(block[i]);
  switch (lighting) {
  case ItemLighting::none: break;
  case ItemLighting::nine_pow4: light_nine(k.data(), 2, false, vertex); break;
  case ItemLighting::nine_pow8: light_nine(k.data(), 3, true, vertex); break;
  case ItemLighting::nine_pow16: light_nine(k.data(), 4, false, vertex); break;
  case ItemLighting::nine_linear: light_nine(k.data(), 0, false, vertex); break;
  case ItemLighting::sixteen_pow4: light_sixteen(k.data(), 2, vertex); break;
  case ItemLighting::sixteen_pow8: light_sixteen(k.data(), 3, vertex); break;
  case ItemLighting::sixteen_pow16: light_sixteen(k.data(), 4, vertex); break;
  case ItemLighting::mirror_pow8: light_mirror(k.data(), 3, vertex); break;
  case ItemLighting::mirror_pow16: light_mirror(k.data(), 4, vertex); break;
  case ItemLighting::body: light_body(k.data(), vertex); break;
  case ItemLighting::body_cube: light_body_cube(k.data(), vertex); break;
  case ItemLighting::gain:  // 0x1530..0x1580: gain 0xC9, limit 0xCA, bias 0xCB
    vertex.colour = to_integers(minimum(maximum(vu::add(k[2], multiply(from_integers(vertex.colour), k[0])), 0.0f), k[1]));
    break;
  case ItemLighting::plane_texture: {  // 0x1658..0x1688
    const Vec4 p = load(vertex.position);
    const Vec4 place = vu::add(vu::add(vu::add(k[3], multiply(k[0], p.x)), multiply(k[1], p.y)), multiply(k[2], p.z));
    vertex.uv = {std::bit_cast<std::uint32_t>(place.x), std::bit_cast<std::uint32_t>(place.y)};
    vertex.colour = to_integers(k[4]);
    break;
  }
  }
}

void run_item_program(const ItemProgram &program, std::uint8_t *memory, std::uint32_t top) noexcept {
  const std::uint32_t count = read(memory, top + 0xC0u)[0] & 0x7FFFu;
  const auto integers = [&](std::uint32_t at, std::size_t lanes, float scale) {
    const Qword raw = read(memory, at);
    Qword converted = raw;
    for (std::size_t lane = 0; lane < lanes; ++lane)
      converted[lane] = std::bit_cast<std::uint32_t>(normal(from_integer(static_cast<std::int32_t>(raw[lane])) * scale));
    write(memory, at, converted, lanes);
  };
  const float factor = normal(read(memory, top + 0xF2u)[3]), other = subtract(1.0f, factor);
  const auto blend = [&](const Vec4 &a, const Vec4 &b) { return vu::add(multiply(a, other), multiply(b, factor)); };
  for (std::uint32_t v = 0; v < count; ++v) {
    const std::uint32_t position = top + v, second = top + 0x40u + v, third = top + 0x80u + v;
    switch (program.conversion) {
    case ItemConversion::none: break;
    case ItemConversion::normal_over_uv:
      integers(position, 3, 1.0f);
      integers(second, 3, kOneOver127);
      break;
    case ItemConversion::uv_and_normal:
      integers(position, 3, 1.0f);
      integers(second, 2, 1.0f / 4096.0f);
      integers(third, 3, kOneOver127);
      break;
    case ItemConversion::uv:
      integers(position, 3, 1.0f);
      integers(second, 2, 1.0f / 4096.0f);
      break;
    case ItemConversion::morph:
    case ItemConversion::morph_bytes: {
      const bool bytes = program.conversion == ItemConversion::morph_bytes;
      const Qword a = read(memory, third), b = read(memory, third + 0x20u);
      const Vec4 colour = bytes ? blend(from_integers(a), from_integers(b)) : blend(load(a), load(b));
      const Vec4 place = blend(load(read(memory, position)), load(read(memory, position + 0x20u)));
      const Vec4 uv = blend(load(read(memory, second)), load(read(memory, second + 0x20u)));
      write(memory, position, bits_of(place), 3);
      write(memory, second, bits_of(uv), 3);
      write(memory, third, bytes ? to_integers(colour) : bits_of(colour), 4);
      break;
    }
    }
  }
  if (program.lighting == ItemLighting::none) return;
  LightBlock block{};
  for (std::uint32_t i = 0; i < light_block_qwords(program.lighting); ++i) block[i] = read(memory, top + kLightBlock + i);
  const bool second_channel = normals_over_uv(program.lighting);
  for (std::uint32_t v = 0; v < count; ++v) {
    const std::uint32_t normal_at = top + (second_channel ? 0x40u : 0x80u) + v;
    LitVertex vertex;
    vertex.position = read(memory, top + v);
    vertex.normal = read(memory, normal_at);
    vertex.colour = read(memory, top + 0x80u + v);
    const Qword next = read(memory, normal_at + 1u);  // not lit yet: the routine writes a vertex behind the one it reads
    vertex.next_normal = {next[0], next[1]};
    light_vertex(program.lighting, block, vertex);
    write(memory, top + 0x80u + v, vertex.colour, 4);
    if (writes_uv(program.lighting)) std::memcpy(memory + ((top + 0x40u + v) & (kQwords - 1)) * 16u, vertex.uv.data(), 8);
  }
}

}  // namespace gt4::coregs3::course
