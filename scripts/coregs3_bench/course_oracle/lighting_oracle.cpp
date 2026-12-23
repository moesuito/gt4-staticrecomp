// The recompiled VU1 microcode against the CPU reference of the item programs (coregs3_vu1_lighting.hpp), on random items.
//
// Every entry of every routine runs on random VU1 memory: whole numbers and light blocks like the game's, values around the
// smallest normal one, and any bit pattern. The microcode is stopped where it would jump to an output loop, and all 1,024 qwords
// must then be equal. extract.py provides program_at (translated game code, never committed); built by run.sh.
#include "coregs3_vu1_lighting.hpp"
#include "vu_recomp_contract.hpp"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

using namespace gt4::coregs3::course;
using Program = gt4::vugen::RunStatus (*)(ps2::Vu0Regs &, std::uint8_t *, gt4::vugen::RunContext &);
Program program_at(std::uint32_t pc);

namespace {
ps2::Vu0Regs g_registers{};
alignas(16) std::uint8_t g_memory[0x4000];
constexpr std::uint32_t kTop = 0x1B3;    // the second buffer of the game
constexpr std::uint32_t kReturn = 0x3FFu;  // vi15: a place no program starts at
std::uint32_t g_itop = 0;
bool g_returned = false;

void run(std::uint32_t pc) {
  const Program program = program_at(pc);
  if (program == nullptr) {
    std::printf("no program at %04X\n", pc);
    std::exit(2);
  }
  gt4::vugen::RunContext context;
  context.budget = 1000000;
  if (program(g_registers, g_memory, context) != gt4::vugen::RunStatus::Completed) std::exit(3);
}
void put(std::uint32_t at, const Qword &q) { std::memcpy(g_memory + (at & 1023u) * 16u, q.data(), 16); }
}  // namespace

namespace ps2::vu {
void kick(int, std::uint32_t) {}
std::uint32_t top() { return kTop; }
std::uint32_t itop() { return g_itop; }
void interpret(int, std::uint32_t pc) {
  if (pc == kReturn * 8u) g_returned = true;
  else run(pc);
}
}  // namespace ps2::vu

// The integer square roots of shaders/coregs3_course.comp, on every mantissa and both parities of the exponent, against the host's
// ERLENG and RSQRT. The shader cuts the exact value; the host rounds a double on the way, so this also shows that no double lands
// on the wrong side of a single. The twins below follow the shader line by line.
std::uint32_t integer_root(std::uint32_t high, std::uint32_t low, std::uint32_t &rest) {
  std::uint32_t root = 0;
  rest = 0;
  for (int bit = 46; bit >= 0; bit -= 2) {
    const std::uint32_t pair = (bit >= 32 ? high >> (bit - 32) : low >> bit) & 3u;
    rest = (rest << 2) | pair;
    const std::uint32_t trial = (root << 2) | 1u;
    root <<= 1;
    if (rest >= trial) rest -= trial, root |= 1u;
  }
  return root;
}
std::uint32_t integer_reciprocal_length(std::uint32_t square) {
  const int exponent = static_cast<int>(square >> 23) - 127;
  const std::uint32_t mantissa = (square & 0x7FFFFFu) | 0x800000u;
  const bool odd = (exponent & 1) != 0;
  std::uint32_t rest;
  std::uint32_t root = integer_root(mantissa >> (odd ? 8 : 9), mantissa << (odd ? 24 : 23), rest);
  if (rest > root) root += 1;
  const int root_exponent = (odd ? exponent - 1 : exponent) / 2;
  if (root == 0x800000u) return static_cast<std::uint32_t>(127 - root_exponent) << 23;
  std::uint32_t quotient = 0x80000000u / root, remainder = 0x80000000u % root;
  for (int digit = 0; digit < 2; ++digit) remainder <<= 8, quotient = (quotient << 8) | (remainder / root), remainder %= root;
  if (2 * remainder > root) quotient += 1;
  return (static_cast<std::uint32_t>(126 - root_exponent) << 23) + (quotient - 0x800000u);
}
std::uint32_t integer_reciprocal_root(std::uint32_t square) {
  const int exponent = static_cast<int>(square >> 23) - 127;
  const std::uint32_t mantissa = (square & 0x7FFFFFu) | 0x800000u;
  const bool odd = (exponent & 1) != 0;
  if (mantissa == 0x800000u && !odd) return static_cast<std::uint32_t>(127 - exponent / 2) << 23;
  const std::uint32_t first = odd ? 0x40000000u : 0x80000000u;
  std::uint32_t low = first / mantissa, high = 0, remainder = first % mantissa;
  for (int digit = 0; digit < 5; ++digit) remainder <<= 8, high = (high << 8) | (low >> 24), low = (low << 8) | (remainder / mantissa), remainder %= mantissa;
  std::uint32_t rest;
  const std::uint32_t root = integer_root(high, low, rest);
  return (static_cast<std::uint32_t>(127 + (odd ? (-exponent - 1) / 2 : -exponent / 2 - 1)) << 23) | (root & 0x7FFFFFu);
}
int check_roots() {
  std::uint64_t length = 0, root = 0;
  for (std::uint32_t exponent = 126; exponent < 128; ++exponent)  // one of each parity; the others only move the exponent
    for (std::uint32_t mantissa = 0; mantissa < 0x800000u; ++mantissa) {
      const std::uint32_t square = exponent << 23 | mantissa;
      const float host = 1.0f / std::sqrt(std::bit_cast<float>(square));  // what reciprocal_length does with the sum of squares
      length += integer_reciprocal_length(square) != std::bit_cast<std::uint32_t>(host) ? 1 : 0;
      root += integer_reciprocal_root(square) != reciprocal_root(0x3F800000u, square) ? 1 : 0;
    }
  std::printf("square roots, 16777216 values: 1/|v| %llu different, RSQRT %llu different\n", static_cast<unsigned long long>(length), static_cast<unsigned long long>(root));
  return length + root == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc > 1 && std::strcmp(argv[1], "roots") == 0) return check_roots();
  const int items = argc > 1 ? std::atoi(argv[1]) : 2000;
  std::mt19937 random(904);
  const auto between = [&](int low, int high) { return static_cast<int>(random() % static_cast<unsigned>(high - low + 1)) + low; };
  const auto real = [&](float low, float high) { return std::bit_cast<std::uint32_t>(low + (high - low) * static_cast<float>(random() & 0xFFFFFFu) / 16777216.0f); };
  const auto lane = [&](int low, int high) { return (random() & 0x807FFFFFu) | static_cast<std::uint32_t>(between(low, high)) << 23; };
  std::uint64_t all_different = 0;
  std::printf("%-22s %-10s %8s %9s %10s\n", "routine", "conversion", "items", "vertices", "different");
  for (std::uint32_t lighting = 0; lighting < kItemLightingCount; ++lighting) {
    for (std::uint32_t entry = 0; entry < 0x4000u; entry += 8) {
      ItemProgram program;
      if (!decode_item_program(entry, program) || program.lighting != static_cast<ItemLighting>(lighting)) continue;
      std::uint64_t different = 0, vertices = 0;
      for (int n = 0; n < items; ++n) {
        const int kind = n % 4;  // 0, 1 game-like, 2 around the smallest values, 3 any bits
        for (std::uint32_t at = 0; at < 1024; ++at) put(at, {random(), random(), random(), random()});
        const std::uint32_t count = static_cast<std::uint32_t>(between(1, 64));
        const bool floats = program.conversion == ItemConversion::none || program.conversion == ItemConversion::morph || program.conversion == ItemConversion::morph_bytes;
        const int spread = between(0, 2) == 0 ? 30000 : between(1, 400);
        if (kind != 3) {
          for (std::uint32_t v = 0; v <= 64; ++v) {
            const auto whole = [&](int low, int high) {
              const int value = between(low, high);
              return floats ? std::bit_cast<std::uint32_t>(static_cast<float>(value)) : static_cast<std::uint32_t>(value);
            };
            const auto small = [&] { return lane(60, 100); };
            const bool tiny = kind == 2 && floats;
            if (v < 64) put(kTop + v, tiny ? Qword{small(), small(), small(), small()} : Qword{whole(-spread, spread), whole(-spread, spread), whole(-spread, spread), random()});
            const bool normals_second = normals_over_uv(program.lighting);
            const Qword unit = floats ? Qword{real(-1, 1), real(-1, 1), real(-1, 1), random()} : Qword{whole(-127, 127), whole(-127, 127), whole(-127, 127), random()};
            const Qword uv = floats ? Qword{real(-8, 8), real(-8, 8), real(-1, 1), random()} : Qword{whole(-32768, 32767), whole(-32768, 32767), random(), random()};
            const bool byte_colour = program.lighting == ItemLighting::gain || program.lighting == ItemLighting::body || program.lighting == ItemLighting::body_cube ||
                                     program.conversion == ItemConversion::morph_bytes;
            const Qword colour = byte_colour ? Qword{random() & 0xFFu, random() & 0xFFu, random() & 0xFFu, random() & 0xFFu} : unit;
            if (v < 64) put(kTop + 0x40 + v, normals_second ? unit : uv);
            if (v < 64) put(kTop + 0x80 + v, reads_normals(program.lighting) && !normals_second ? unit : colour);
          }
          for (std::uint32_t i = 0; i < 16; ++i) {
            const bool light = kind == 2;
            put(kTop + kLightBlock + i, light ? Qword{lane(50, 130), lane(50, 130), lane(50, 130), lane(50, 130)}
                                        : i < 3 ? Qword{real(-1, 1), real(-1, 1), real(-1, 1), real(-1, 1)}
                                                : Qword{real(-20, 200), real(-20, 200), real(-20, 200), real(0, 255)});
          }
          if (between(0, 1) == 0) put(kTop + 0xCC, {real(-3000, 3000), real(-3000, 3000), real(-3000, 3000), real(0, 1)});
        }
        put(kTop + 0xC0, {(random() & 0xFFFF0000u) | 0x8000u | count, random(), random(), random()});
        if (kind != 3) put(kTop + 0xF2, {random(), random(), random(), real(0, 1)});
        std::vector<std::uint8_t> before(g_memory, g_memory + sizeof g_memory), reference = before;

        for (unsigned r = 1; r < 32; ++r)
          for (unsigned l = 0; l < 4; ++l) g_registers.vf[r].w[l] = random();
        for (unsigned r = 1; r < 16; ++r) g_registers.vi[r] = static_cast<std::uint16_t>(random());
        g_registers.vf[0] = {};
        g_registers.vf[0].w[3] = 0x3F800000u;
        g_registers.vi[0] = 0;
        g_registers.vi[1] = static_cast<std::uint16_t>(entry / 8);  // 0x0048: XITOP vi1, JR vi1
        g_registers.vi[2] = kTop;
        g_registers.vi[15] = kReturn;
        g_registers.mac = random() & 0xFFFFu;
        g_itop = entry / 8;
        g_returned = false;
        run(entry);
        if (!g_returned) std::exit(4);
        run_item_program(program, reference.data(), kTop);
        vertices += count;
        if (std::memcmp(reference.data(), g_memory, sizeof g_memory) == 0) continue;
        if (++different != 1) continue;
        for (std::uint32_t word = 0; word < 4096; ++word) {
          std::uint32_t mine, theirs, old;
          std::memcpy(&mine, reference.data() + word * 4, 4);
          std::memcpy(&theirs, g_memory + word * 4, 4);
          std::memcpy(&old, before.data() + word * 4, 4);
          if (mine == theirs) continue;
          std::printf("  entry %04X item %d kind %d: TOP+%02X lane %u is %08X, the microcode has %08X (before %08X)\n", entry, n, kind, word / 4 - kTop, word % 4, mine, theirs, old);
          break;
        }
      }
      static const char *const kConversions[] = {"none", "1908", "1878", "1810", "1990", "1A38"};
      std::printf("%-22s %-10s %8d %9llu %10llu\n", item_lighting_name(program.lighting), kConversions[static_cast<std::size_t>(program.conversion)], items,
                  static_cast<unsigned long long>(vertices), static_cast<unsigned long long>(different));
      all_different += different;
    }
  }
  return all_different == 0 ? 0 : 1;
}
