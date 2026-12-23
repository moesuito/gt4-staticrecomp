// The recompiled VU1 microcode against the CPU reference of the item programs (coregs3_vu1_lighting.hpp), on random items.
//
// Every entry of every routine runs on random VU1 memory: whole numbers and light blocks like the game's, values around the
// smallest normal one, and any bit pattern. The microcode is stopped where it would jump to an output loop, and all 1,024 qwords
// must then be equal. extract.py provides program_at (translated game code, never committed); built by run.sh.
#include "coregs3_vu1_lighting.hpp"
#include "vu_recomp_contract.hpp"

#include <bit>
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

int main(int argc, char **argv) {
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
