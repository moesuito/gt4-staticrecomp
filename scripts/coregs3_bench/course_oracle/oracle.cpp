// The recompiled VU1 microcode against the CPU reference of the track program, on random items.
//
// A captured scene only uses some of the output loops and rarely clips. Here every stub runs with random triangles near
// the frustum's planes, and every emitted GIF qword is compared. extract.py provides program_at (translated game code,
// never committed); this file is built by run.sh.
#include "coregs3_course_program.hpp"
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
constexpr std::uint32_t kTop = 0;
std::vector<std::vector<Qword>> g_kicks;

Qword read(std::uint32_t at) {
  Qword q;
  std::memcpy(q.data(), g_memory + (at & 1023u) * 16u, 16);
  return q;
}
void write(std::uint32_t at, const Qword &q) { std::memcpy(g_memory + (at & 1023u) * 16u, q.data(), 16); }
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
}  // namespace

namespace ps2::vu {
void kick(int, std::uint32_t address) {
  std::vector<Qword> packet;
  const std::uint32_t count = read(address)[0] & 0x7FFFu;
  for (std::uint32_t i = 0; i < 1 + 3 * count; ++i) packet.push_back(read(address + i));
  g_kicks.push_back(packet);
}
std::uint32_t top() { return kTop; }
std::uint32_t itop() { return 0x0080u / 8u; }
void interpret(int, std::uint32_t pc) { run(pc); }
}  // namespace ps2::vu

int main(int argc, char **argv) {
  const int items = argc > 1 ? std::atoi(argv[1]) : 20000;
  std::mt19937 random(90);
  const auto between = [&](int low, int high) { return static_cast<int>(random() % static_cast<unsigned>(high - low + 1)) + low; };
  const auto real = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() & 0xFFFFFFu) / 16777216.0f; };
  const auto bits = [](float x, float y, float z, float w) {
    return Qword{std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y), std::bit_cast<std::uint32_t>(z), std::bit_cast<std::uint32_t>(w)};
  };
  std::printf("%-24s %-8s %8s %9s %8s %8s %8s %8s %8s %9s %9s %9s\n", "output loop", "input", "items", "vertices", "drawn", "start",
              "outside", "clipped", "facing", "polygons", "poly.vtx", "different");
  std::uint64_t all_different = 0;
  for (std::uint32_t index = 0; index < 24; index += 2) {
    CourseStub stub;
    if (!decode_course_stub(0x1B08u + index * 0x28u, stub)) return 4;
    std::uint64_t vertices_seen = 0, polygons_seen = 0, polygon_vertices = 0, different = 0, cull[kCourseCullCount] = {};
    std::uint64_t state_differs = 0;
    for (int n = 0; n < items; ++n) {
      std::memset(g_memory, 0, sizeof g_memory);
      g_registers = {};
      g_registers.vf[0].w[3] = 0x3F800000u;
      g_kicks.clear();
      // A camera-like matrix: x and y scaled, w = depth, z = a * depth + b, all slightly rotated.
      const float near_plane = real(20, 200), far_plane = near_plane * real(4, 40), depth = far_plane / (far_plane - near_plane);
      CourseConstants constants;
      const float tilt = real(-0.3f, 0.3f), s = real(0.5f, 3.0f);
      constants.column = {bits(s, tilt * s, tilt * depth, tilt), bits(-tilt, s, -tilt * depth, -tilt),
                          bits(real(-0.2f, 0.2f), real(-0.2f, 0.2f), (2 * depth - 1), 1.0f),
                          bits(real(-50, 50), real(-50, 50), -2 * depth * near_plane, real(-1, 1))};
      const float fog_floor = real(0, 255);
      constants.scale = bits(320, -224, -8388095.5f, 255 - fog_floor);
      constants.offset = bits(2048, 2048, 8388096.5f, fog_floor + 0.1f);
      constants.limit = {0x7FFFFFFFu, 0x7FFFFFFFu, 0x7FFFFFFFu, std::bit_cast<std::uint32_t>(real(0, far_plane))};
      constants.guard = bits(0.5f, 0.5f, 1, 1);

      const std::uint32_t count = static_cast<std::uint32_t>(between(3, 62));
      std::vector<std::uint32_t> strips;
      for (std::uint32_t left = count; left != 0;) {
        std::uint32_t length = static_cast<std::uint32_t>(between(3, 12));
        if (length > left || left - length < 3) length = left;
        strips.push_back(length);
        left -= length;
      }
      std::vector<CourseVertexInput> vertices(count);
      const int spread = between(0, 3) == 0 ? 8000 : between(50, 1500);
      const int cx = between(-600, 600), cy = between(-600, 600), cz = between(-300, 1500);
      for (CourseVertexInput &v : vertices) {
        v.position = {static_cast<std::uint32_t>(cx + between(-spread, spread)), static_cast<std::uint32_t>(cy + between(-spread, spread)),
                      static_cast<std::uint32_t>(cz + between(-spread, spread))};
        v.uv = {static_cast<std::uint32_t>(between(-32768, 32767)), static_cast<std::uint32_t>(between(-32768, 32767))};
        v.colour = {random() & 0xFFu, random() & 0xFFu, random() & 0xFFu, random() & 0xFFu};
        if (!stub.dispatches_itop) convert_course_input(v);
      }
      const Qword tag{0x8000u | count, 0x301E4000u, 0x1412u, 0};
      for (std::uint32_t i = 0; i < count; ++i) {
        write(kTop + i, {vertices[i].position[0], vertices[i].position[1], vertices[i].position[2], 0});
        write(kTop + 0x40 + i, {vertices[i].uv[0], vertices[i].uv[1], 0, 0});
        write(kTop + 0x80 + i, vertices[i].colour);
      }
      for (std::uint32_t i = 0; i <= strips.size(); ++i) {
        Qword q = read(kTop + 0x40 + i);
        q[3] = i == 0 ? static_cast<std::uint32_t>(strips.size()) : 3 * (strips[i - 1] - 2);
        write(kTop + 0x40 + i, q);
      }
      write(kTop + 0xC0, tag);
      for (std::uint32_t i = 0; i < 4; ++i) write(kTop + 0xC1 + i, constants.column[i]);
      write(kTop + 0xC5, constants.scale);
      write(kTop + 0xC6, constants.offset);
      write(kTop + 0xC7, constants.limit);
      write(kTop + 0xC8, constants.guard);
      write(kTop + 0xD9, {0x8000u, 0, 0, 0});
      // Whatever earlier programs left in the registers a stub does not load must not matter (step 3 leaves garbage there).
      const std::vector<std::uint8_t> start(g_memory, g_memory + sizeof g_memory);
      run(0x1B08u + index * 0x28u);
      const std::vector<std::vector<Qword>> clean = g_kicks;

      std::memcpy(g_memory, start.data(), start.size());
      g_kicks.clear();
      for (unsigned r = 1; r < 32; ++r)
        for (unsigned lane = 0; lane < 4; ++lane) g_registers.vf[r].w[lane] = static_cast<std::uint32_t>(random());
      for (unsigned r = 1; r < 16; ++r) g_registers.vi[r] = static_cast<std::uint16_t>(random());
      for (unsigned lane = 0; lane < 4; ++lane) g_registers.acc.w[lane] = static_cast<std::uint32_t>(random());
      g_registers.q = static_cast<std::uint32_t>(random());
      g_registers.i = static_cast<std::uint32_t>(random());
      g_registers.mac = static_cast<std::uint32_t>(random()) & 0xFFFFu;
      g_registers.clip = static_cast<std::uint32_t>(random()) & 0xFFFFFFu;
      run(0x1B08u + index * 0x28u);
      // Lane w of the STQ qwords (r.vf9) is among the compared bytes.
      if (g_kicks != clean) state_differs += 1;


      CourseResult expected;
      std::string error;
      if (!run_course_program(constants, stub, vertices, strips, expected, error)) return 5;
      const std::size_t lead = stub.kicks_state ? 1u : 0u;
      if (g_kicks.size() != lead + expected.polygons.size() + 1) {
        different += 1;
        continue;
      }
      const auto compare = [&](const std::vector<Qword> &packet, const std::vector<CourseVertex> &list) {
        if (packet.size() != 1 + 3 * list.size()) {
          different += 1;
          return;
        }
        for (std::size_t v = 0; v < list.size(); ++v) {
          const Qword &stq = packet[1 + 3 * v];
          const bool equal = stq[0] == list[v].stq[0] && stq[1] == list[v].stq[1] && stq[2] == list[v].stq[2] &&
                             packet[2 + 3 * v] == list[v].rgba && packet[3 + 3 * v] == list[v].xyzf;
          if (!equal) different += 1;
        }
      };
      for (std::size_t p = 0; p < expected.polygons.size(); ++p) {
        compare(g_kicks[lead + p], expected.polygons[p]);
        polygon_vertices += expected.polygons[p].size();
      }
      compare(g_kicks.back(), expected.strip);
      polygons_seen += expected.polygons.size();
      vertices_seen += count;
      for (const CourseVertex &v : expected.strip) cull[static_cast<std::size_t>(v.cull)] += 1;
    }
    std::printf("%-24s %-8s %8d %9llu %8llu %8llu %8llu %8llu %8llu %9llu %9llu %9llu\n", course_output_name(stub.output),
                stub.dispatches_itop ? "integer" : "float", items, static_cast<unsigned long long>(vertices_seen),
                static_cast<unsigned long long>(cull[0]), static_cast<unsigned long long>(cull[1]), static_cast<unsigned long long>(cull[2]),
                static_cast<unsigned long long>(cull[3]), static_cast<unsigned long long>(cull[4]),
                static_cast<unsigned long long>(polygons_seen), static_cast<unsigned long long>(polygon_vertices),
                static_cast<unsigned long long>(different));
    all_different += different + state_differs;
    if (state_differs != 0) std::printf("  %llu items kick other bytes from another register state\n", static_cast<unsigned long long>(state_differs));
  }
  return all_different == 0 ? 0 : 1;
}
