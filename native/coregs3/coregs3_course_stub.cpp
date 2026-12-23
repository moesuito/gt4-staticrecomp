// TASK-090 CoreGS 3.0, course cutover steps 3 and 4: what stands in the VU1 program table for its 24 output stubs (48 entries).
//
// scripts/coregs3_course_stubs.py renames those entries of the generated table to the functions below. With the switch off,
// or for an item the graphics card may not do, they call the recompiled microcode. Otherwise the item leaves as one course
// record in the place of its GIF packet, and VU1 is left as a later program may see it:
//   * vf23..vf26, vf28..vf31, the constants, when the stub loads them (0x0000); vf27 = vf26;
//   * vf9.zw as each output loop leaves it, because the programs at ITOP 0x1278..0x12C8 read it: (1, 0), and (1, 3072) after the
//     one-sided clip loops (0x2830, 0x2B60);
//   * the item's positions and UVs converted in place (0x1810);
//   * qword 0x366 of the clip loops: the address of the output packet in lane x (one-sided loops), and in lane y the clipper's
//     count, which every item starts at zero;
//   * TPC, though only a VIF MSCNT reads it and GT4 sends none (docs/MTVU-PLAN.md section 2).
// An item of another program (GT4_COREGS3_CARS=1) goes one of two ways:
//   * its program is one the shader has: nothing runs here. What the lighting would leave in VU1 memory, a colour and for the
//     paint a texture coordinate per vertex, is left as a marker and computed only if a later item reads it (LazyLight);
//   * any other, or numbers the shader does not get: the program runs as microcode, the lighting included, and the graphics card
//     takes the place of the output loop alone, with the same rules.
// Nothing else a course loop writes is read by a program that starts after it: scripts/coregs3_bench/vu1_liveness.py on the
// microcode, and runs with garbage in everything else (GT4_COREGS3_COURSE_POISON=1).
#include "coregs3_course_item.hpp"
#include "coregs3_vu1_census.hpp"
#include "coregs3_vu1_lighting.hpp"
#include "mtvu_runtime.hpp"
#include "vu_recomp_contract.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace ps2::vu {
// The capsule's program chain (vu_micro.cpp): while an MSCAL runs, a jump out of a recompiled function only queues its target.
extern std::int64_t g_chained;
void run_entry(int unit, std::uint32_t pc);
}  // namespace ps2::vu

namespace gt4::coregs3::course {
namespace {

using gt4::vugen::ProgramFunction;
using gt4::vugen::RunContext;
using gt4::vugen::RunStatus;
using ps2::Reg128;
using ps2::Vu0Regs;

constexpr std::uint32_t kOutputArea = 0xF2;   // TOP+0xF2, the GIF packet the skipped program would build
constexpr std::uint32_t kPacketAddress = 0x366;
// Qwords 871..876: registers the clip loops save around their clipper (0x24B0, 0x2F40, 0x2FA8) and load again after it (0x3CF8,
// 0x2F78). Always written before they are read, so the skipped program's values are not reproduced.
constexpr std::uint32_t kClipSpill = 0x367, kClipSpillEnd = 0x36D;

// Where each output loop ends, as TPC. The loop at 0x2300 has an end in each of its unrolled copies; this is the first.
constexpr std::uint32_t kEndOf[6] = {0x2058, 0x22D0, 0x22D0, 0x25C0, 0x2A28, 0x2D58};

Qword lanes_of(const Reg128 &value) { return {value.w[0], value.w[1], value.w[2], value.w[3]}; }
void store(Reg128 &to, const Qword &from) { std::memcpy(&to, from.data(), 16); }

CourseConstants held_constants(const Vu0Regs &r) {
  CourseConstants c;
  for (std::size_t i = 0; i < 4; ++i) c.column[i] = lanes_of(r.vf[28 + i]);
  c.scale = lanes_of(r.vf[25]);
  c.offset = lanes_of(r.vf[26]);
  c.limit = lanes_of(r.vf[24]);
  c.guard = lanes_of(r.vf[23]);
  return c;
}

void leave_state(Vu0Regs &r, std::uint8_t *memory, std::uint32_t top, const CourseStub &stub, const CourseItemRead &item) {
  const CourseRecord &record = item.record;
  if (record.lighting == 0 && stub.dispatches_itop) convert_item_in_place(memory, top, item);
  if (record.output >= 3) {
    const std::uint32_t packet = (top + kOutputArea) & 0xFFFFu, count = 0;
    if (record.output >= 4) std::memcpy(memory + kPacketAddress * 16u, &packet, 4);
    std::memcpy(memory + kPacketAddress * 16u + 4, &count, 4);
  }
  if (stub.loads_constants) {
    for (std::size_t i = 0; i < 4; ++i) store(r.vf[28 + i], record.constants.column[i]);
    store(r.vf[25], record.constants.scale);
    store(r.vf[26], record.constants.offset);
    store(r.vf[24], record.constants.limit);
    store(r.vf[23], record.constants.guard);
  }
  r.vf[27] = r.vf[26];
  r.vf[9].w[2] = 0x3F800000u;
  r.vf[9].w[3] = record.output >= 4 ? 0x45400000u : 0u;
  r.tpc = kEndOf[record.output];
}

std::uint64_t switch_number(const char *name) {
  const char *value = std::getenv(name);
  return value == nullptr ? 0 : std::strtoull(value, nullptr, 10);
}

// ---- What a skipped lighting routine would leave in VU1 memory -------------------------------------------------------

// The next item of the same half of VU1's double buffer nearly always uploads its own colours and coordinates over the old
// ones, so the lit values are not computed. Each vertex keeps a marker, which names the item it came from, in the place of its
// colour (four lanes at 0x80) and of the coordinate the paint's routine writes (two lanes at 0x40). Whoever is about to read a
// channel settles it first. A marker is a NaN: no unpacked whole number and no finite float has its bits.
class LazyLight {
public:
  static constexpr std::uint32_t kItems = 64;

  // A place for the next item; what is still marked with its last use is computed first.
  CourseItemRead &next(std::uint8_t *memory) {
    place_ = (place_ + 1) % kItems;
    Entry &entry = entries_[place_];
    if (entry.live) {
      settle(memory, entry.top + 0x40u, entry.item.record.vertex_count, place_);
      settle(memory, entry.top + 0x80u, entry.item.record.vertex_count, place_);
      entry.live = false;
    }
    return entry.item;
  }

  // An item starts at `top`. The game has two places that do not touch, the halves of the double buffer; with any other layout the
  // channels of one item could lie over other channels of an older one, so nothing stays marked across the change.
  void enter(std::uint8_t *memory, std::uint32_t top) {
    if (tops_[0] == top || tops_[1] == top) return;
    if (tops_[0] != kNoTop && tops_[1] == kNoTop && apart(tops_[0], top)) {
      tops_[1] = top;
      return;
    }
    settle(memory, 0, kVu1Qwords, kItems);
    tops_ = {top, kNoTop};
  }

  // Marks the vertices of the item last read into next().
  void mark(std::uint8_t *memory, std::uint32_t top) {
    Entry &entry = entries_[place_];
    entry.top = top;
    entry.live = any_ = true;
    const std::uint32_t marker = kMarker | place_, both[4] = {marker, marker, marker, marker};
    const bool uv = writes_uv(static_cast<ItemLighting>(entry.item.record.lighting));
    for (std::uint32_t v = 0; v < entry.item.record.vertex_count; ++v) {
      std::memcpy(at(memory, top + 0x80u + v), both, 16);
      if (uv) std::memcpy(at(memory, top + 0x40u + v), both, 8);
    }
  }

  // Computes what is marked in the first `uvs` qwords from TOP+0x40 and the first `colours` from TOP+0x80.
  void settle_channels(std::uint8_t *memory, std::uint32_t top, std::uint32_t uvs, std::uint32_t colours) {
    if (!any_) return;
    settle(memory, top + 0x40u, uvs, kItems);
    settle(memory, top + 0x80u, colours, kItems);
  }

private:
  static constexpr std::uint32_t kMarker = 0xFFB1D100u, kNoTop = ~0u;
  struct Entry {
    CourseItemRead item;
    std::uint32_t top = 0;
    bool live = false;
  };

  static std::uint8_t *at(std::uint8_t *memory, std::uint32_t qword) { return memory + (qword & (kVu1Qwords - 1)) * 16u; }
  // An item and its output packet take 0x1B3 qwords.
  static bool apart(std::uint32_t a, std::uint32_t b) { return ((b - a) & (kVu1Qwords - 1)) >= 0x1B3u && ((a - b) & (kVu1Qwords - 1)) >= 0x1B3u; }

  // `only`: the markers of one item, or kItems for every one.
  void settle(std::uint8_t *memory, std::uint32_t first, std::uint32_t count, std::uint32_t only) {
    for (std::uint32_t q = first; q < first + count; ++q) {
      std::uint32_t lane;
      std::memcpy(&lane, at(memory, q), 4);
      if ((lane & ~(kItems - 1)) != kMarker || (only != kItems && (lane & (kItems - 1)) != only)) continue;
      const Entry &entry = entries_[lane & (kItems - 1)];
      const std::uint32_t offset = (q - entry.top) & (kVu1Qwords - 1), vertex = offset & 0x3Fu;
      const CoursePayload payload = entry.item.payload();
      const LitVertex lit = light_record_vertex(entry.item.record, payload, light_block_of(entry.item.record, payload), vertex);
      if (offset >= 0x80u) std::memcpy(at(memory, q), lit.colour.data(), 16);
      else std::memcpy(at(memory, q), lit.uv.data(), 8);
      ++course_worker_counters().settled_values;
    }
  }

  std::array<Entry, kItems> entries_{};
  std::uint32_t place_ = 0;
  bool any_ = false;
  std::array<std::uint32_t, 2> tops_{kNoTop, kNoTop};
};
LazyLight &lazy_light() {
  static LazyLight light;  // the VU1 worker's
  return light;
}

// What leave_state does for an item whose lighting is skipped too: the conversion in place, then the markers.
void leave_lit_channels(std::uint8_t *memory, std::uint32_t top, const ItemProgram &program, const CourseItemRead &item) {
  const std::uint32_t count = item.record.vertex_count;
  const bool uv = program.conversion == ItemConversion::uv_and_normal || program.conversion == ItemConversion::uv;
  const auto *normals = reinterpret_cast<const std::uint8_t *>(item.vertices.data() + count);
  if (program.conversion != ItemConversion::none) {
    for (std::uint32_t v = 0; v < count; ++v) {
      std::memcpy(memory + ((top + v) & (kVu1Qwords - 1)) * 16u, item.vertices[v].position.data(), 12);
      std::uint8_t *second = memory + ((top + 0x40u + v) & (kVu1Qwords - 1)) * 16u;
      if (uv) std::memcpy(second, item.vertices[v].uv.data(), 8);
      else std::memcpy(second, normals + 12 * v, 12);  // the routine writes over lanes x and y
    }
  }
  lazy_light().mark(memory, top);
}

// ---- GT4_COREGS3_COURSE_VERIFY=N and GT4_COREGS3_COURSE_POISON=1 -----------------------------------------------------

struct Snapshot {
  Vu0Regs registers;
  std::vector<std::uint8_t> memory;
};

// The GIF packet of an item as VU1 kicks it, from the CPU reference. Lane w of the STQ qword is not part of the format.
std::vector<Qword> packet_of(const CourseItemRead &item, std::size_t &polygons, std::string &error) {
  CourseResult result;
  std::vector<Qword> packet(1);
  if (!run_course_record(item.record, item.payload(), result, error)) return {};
  polygons = result.polygons.size();
  for (const CourseVertex &vertex : result.strip) {
    packet.push_back(vertex.stq);
    Qword rgba = vertex.rgba;
    packet.push_back(rgba);
    packet.push_back(vertex.xyzf);
  }
  return packet;
}

void report_difference(std::uint32_t entry, const char *what, std::uint32_t at, std::uint32_t native, std::uint32_t microcode) {
  CourseWorkerCounters &counters = course_worker_counters();
  if (++counters.verify_differences <= 16)
    std::fprintf(stderr, "[course] verify: entry 0x%04X %s %u: %08X, the microcode has %08X\n", entry, what, at, native, microcode);
}

// Whether a program starts one of the six output loops.
bool is_output_loop(std::uint32_t pc) { return pc == 0x1EC8u || pc == 0x2058u || pc == 0x2070u || pc == 0x2300u || pc == 0x27A8u || pc == 0x2AD8u; }

// Runs the programs queued by a jump until none is left or, with `stop_at_loop`, an output loop is next, which stays queued.
void run_chain(bool stop_at_loop) {
  while (ps2::vu::g_chained >= 0) {
    const std::uint32_t pc = static_cast<std::uint32_t>(ps2::vu::g_chained);
    if (stop_at_loop && is_output_loop(pc)) return;
    ps2::vu::g_chained = -1;
    ps2::vu::run_entry(1, pc);
  }
}

// Runs the microcode on a copy of the state the item started from and compares everything it leaves and emits. `r` and
// `memory` hold the native result on entry and on return; with `poison`, whatever the microcode changed and the native path does
// not reproduce is then filled with garbage, so that a later program that reads it shows.
// `original` is null when the item starts at the output loop `entry`.
void verify(std::uint32_t entry, ProgramFunction original, const Snapshot &before, const CourseItemRead &item, bool kicks_state,
            Vu0Regs &r, std::uint8_t *memory, bool poison) {
  CourseWorkerCounters &counters = course_worker_counters();
  ++counters.verified;
  const Vu0Regs native = r;
  const std::vector<std::uint8_t> native_memory(memory, memory + kVu1Qwords * 16u);
  const std::uint32_t top = ps2::vu::top();
  std::vector<std::uint8_t> settled = native_memory;  // with the values the markers stand for
  lazy_light().settle_channels(settled.data(), top, kMaxItemVertices, kMaxItemVertices);

  r = before.registers;
  std::memcpy(memory, before.memory.data(), before.memory.size());
  std::vector<std::vector<std::uint8_t>> kicks;
  gt4::mtvu::set_path1_capture(&kicks);
  RunContext context{gt4::vugen::kInterpreterInstructionBudget, 0};
  const std::int64_t chained = ps2::vu::g_chained;
  ps2::vu::g_chained = -1;
  if (original == nullptr) ps2::vu::g_chained = entry;
  else if (original(r, memory, context) == RunStatus::BudgetExhausted) ps2::vu::g_chained = context.resume_pc;
  run_chain(false);
  ps2::vu::g_chained = chained;
  gt4::mtvu::set_path1_capture(nullptr);

  const auto same_register = [&](unsigned reg, unsigned first, unsigned last) {
    for (unsigned lane = first; lane <= last; ++lane)
      if (native.vf[reg].w[lane] != r.vf[reg].w[lane]) report_difference(entry, "vf*4+lane", reg * 4 + lane, native.vf[reg].w[lane], r.vf[reg].w[lane]);
  };
  for (const unsigned reg : {23u, 24u, 25u, 26u, 28u, 29u, 30u, 31u}) same_register(reg, 0, 3);
  same_register(9, 2, 3);
  if (native.tpc != r.tpc && item.record.output != 3) report_difference(entry, "tpc", 0, native.tpc, r.tpc);
  const std::uint32_t output_end = top + kOutputArea + 1 + 3 * item.record.vertex_count;
  for (std::uint32_t q = 0; q < kVu1Qwords; ++q) {
    const std::uint32_t from_output = (q - (top + kOutputArea)) & (kVu1Qwords - 1);
    if (from_output < output_end - (top + kOutputArea) || (q >= kClipSpill && q < kClipSpillEnd)) continue;
    for (std::uint32_t lane = 0; lane < 4; ++lane) {
      std::uint32_t mine, theirs;
      std::memcpy(&mine, settled.data() + q * 16 + lane * 4, 4);
      std::memcpy(&theirs, memory + q * 16 + lane * 4, 4);
      if (mine != theirs) report_difference(entry, "memory word", q * 4 + lane, mine, theirs);
    }
  }
  std::size_t polygons = 0;
  std::string error;
  std::vector<Qword> expected = packet_of(item, polygons, error);
  const std::size_t lead = kicks_state ? 1u : 0u;
  if (kicks.size() != lead + 1 || polygons != 0 || expected.size() * 16 != kicks.back().size()) {
    report_difference(entry, "packets", 0, static_cast<std::uint32_t>(lead + 1), static_cast<std::uint32_t>(kicks.size()));
  } else {
    std::memcpy(expected[0].data(), native_memory.data() + ((top + 0xC0u) & (kVu1Qwords - 1)) * 16u, 16);
    for (std::size_t q = 0; q < expected.size(); ++q) {
      Qword kicked;
      std::memcpy(kicked.data(), kicks.back().data() + q * 16, 16);
      const bool colour = q != 0 && q % 3 == 2, stq = q % 3 == 1;
      for (std::size_t lane = 0; lane < 4; ++lane) {
        if (stq && lane == 3) continue;
        // The GS reads eight bits of a colour, and the paint's light does go beyond them.
        const std::uint32_t read = colour ? 0xFFu : ~0u, mine = expected[q][lane] & read, theirs = kicked[lane] & read;
        if (mine != theirs) report_difference(entry, "GIF word", static_cast<std::uint32_t>(q * 4 + lane), mine, theirs);
      }
    }
  }

  const Vu0Regs microcode = r;
  r = native;
  std::memcpy(memory, native_memory.data(), native_memory.size());
  if (!poison) return;
  std::uint32_t garbage = 0x7E57C0DEu ^ static_cast<std::uint32_t>(counters.verified);
  const auto next = [&] { return garbage = garbage * 1664525u + 1013904223u; };
  for (unsigned reg = 1; reg < 32; ++reg) {
    if ((reg >= 23 && reg != 27)) continue;
    for (unsigned lane = 0; lane < 4; ++lane) {
      if ((reg == 9 && lane >= 2) || microcode.vf[reg].w[lane] == before.registers.vf[reg].w[lane]) continue;
      r.vf[reg].w[lane] = next();
      ++counters.poisoned_lanes;
    }
  }
  for (unsigned reg = 1; reg < 16; ++reg) {
    if (microcode.vi[reg] == before.registers.vi[reg]) continue;
    r.vi[reg] = static_cast<std::uint16_t>(next());
    ++counters.poisoned_lanes;
  }
  for (unsigned lane = 0; lane < 4; ++lane) r.acc.w[lane] = next();
  r.q = std::bit_cast<decltype(r.q)>(next());
  r.i = std::bit_cast<decltype(r.i)>(next());
  r.mac = next() & 0xFFFFu;
  if (item.record.output >= 3) r.clip = next() & 0xFFFFFFu;
  if (item.record.output >= 3)
    for (std::uint32_t at = kClipSpill * 16; at < kClipSpillEnd * 16; at += 4) {
      const std::uint32_t value = next();
      std::memcpy(memory + at, &value, 4);
    }
  for (std::uint32_t q = top + kOutputArea; q < output_end; ++q)
    for (std::uint32_t lane = 0; lane < 4; ++lane) {
      const std::uint32_t value = next();
      std::memcpy(memory + (q & (kVu1Qwords - 1)) * 16 + lane * 4, &value, 4);
    }
}

// ---- GT4_VU1_CENSUS (coregs3_vu1_census.hpp) --------------------------------------------------------------------------

// Every lane of `count` qwords equal: the channel was not uploaded again since it was remembered.
bool unchanged(const std::uint8_t *memory, const std::vector<std::uint8_t> &old, std::uint32_t at, std::uint32_t count) {
  for (std::uint32_t v = 0; v < count; ++v) {
    const std::size_t place = ((at + v) & (kVu1Qwords - 1)) * 16u;
    if (std::memcmp(memory + place, old.data() + place, 8) != 0) return false;  // lanes x and y; w may hold the strip table
  }
  return true;
}

// Runs the item as the runtime would, one program of its chain at a time, with the time of each half.
RunStatus run_for_census(std::uint32_t entry, ProgramFunction original, Vu0Regs &r, std::uint8_t *memory, RunContext &context) {
  static std::array<std::vector<std::uint8_t>, 2> left;  // VU1 memory after the last item of each half of the double buffer
  static std::array<std::uint32_t, 2> left_top{~0u, ~0u};
  static std::array<bool, 2> lit_colours{}, lit_uv{};  // the channel was last written by a lighting routine
  CourseStub stub;
  if (!decode_course_stub(entry, stub) || ps2::vu::g_chained >= 0) return original(r, memory, context);
  const std::uint32_t top = ps2::vu::top();
  const std::size_t half = top == left_top[0] || left_top[0] == ~0u ? 0u : 1u;
  std::uint32_t tag[2];
  std::memcpy(tag, memory + ((top + 0xC0u) & (kVu1Qwords - 1)) * 16u, 8);
  CensusItem item;
  item.program = stub.dispatches_itop ? (ps2::vu::itop() * 8u) & 0x3FFFu : 0u;
  item.output = stub.output;
  item.vertices = tag[0] & 0x7FFFu;
  item.prim = (tag[1] >> 15) & 0x7FFu;
  const std::uint32_t looked_at = item.vertices < kMaxItemVertices ? item.vertices : kMaxItemVertices;
  if (left_top[half] == top) {
    item.old_positions = unchanged(memory, left[half], top, looked_at);
    item.old_uv = unchanged(memory, left[half], top + 0x40u, looked_at);
    item.old_colours = unchanged(memory, left[half], top + 0x80u, looked_at);
  }
  ItemProgram program;
  const bool known = stub.dispatches_itop && decode_item_program(item.program, program);
  const bool textured = (item.prim & 0x10u) != 0, reads_uv = textured || (known && normals_over_uv(program.lighting));
  lit_colours[half] = lit_colours[half] && item.old_colours;
  lit_uv[half] = lit_uv[half] && item.old_uv;
  item.reads_lit = lit_colours[half] || (lit_uv[half] && reads_uv);
  if (known && reads_normals(program.lighting)) {
    lit_colours[half] = true;
    if (normals_over_uv(program.lighting)) lit_uv[half] = true;
  }

  using Clock = std::chrono::steady_clock;
  const auto since = [](Clock::time_point start) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
  };
  Clock::time_point start = Clock::now();
  RunStatus status = original(r, memory, context);
  if (status != RunStatus::Completed) return status;
  bool in_loop = false;
  while (ps2::vu::g_chained >= 0) {
    const std::uint32_t pc = static_cast<std::uint32_t>(ps2::vu::g_chained);
    ps2::vu::g_chained = -1;
    if (is_output_loop(pc) && !in_loop) {
      item.program_ns = since(start);
      in_loop = true;
      CourseStub converted = stub;
      converted.dispatches_itop = false;  // the program has left float input
      CourseItemRead read;
      item.refusal = read_course_item(memory, top, converted, held_constants(r), read);
      start = Clock::now();
    }
    ps2::vu::run_entry(1, pc);
  }
  item.loop_ns = since(start);
  if (census_counting()) census_note(item);
  left_top[half] = top;
  left[half].assign(memory, memory + kVu1Qwords * 16u);
  return RunStatus::Completed;
}

// Takes one item to the graphics card, or says why not. `entry` and `original` are what the microcode would run. With `program`
// the graphics card also does the lighting.
CourseRefusal take_item(std::uint32_t entry, ProgramFunction original, const CourseStub &stub, const ItemProgram *program, bool kicks_state,
                        Vu0Regs &r, std::uint8_t *memory) {
  static const std::uint64_t verify_every = switch_number("GT4_COREGS3_COURSE_VERIFY");
  static const bool poison = switch_number("GT4_COREGS3_COURSE_POISON") != 0;
  static std::uint64_t taken = 0;
  static CourseItemRead unlit;
  if (!course_consumer()) return CourseRefusal::not_ready;
  const std::uint32_t top = ps2::vu::top();
  CourseItemRead &item = program != nullptr ? lazy_light().next(memory) : unlit;
  const CourseRefusal refusal = program != nullptr ? read_lit_item(memory, top, stub, held_constants(r), *program, item)
                                                   : read_course_item(memory, top, stub, held_constants(r), item);
  if (refusal == CourseRefusal::fog) note_refused_fog(item.record.constants);
  if (refusal != CourseRefusal::none) return refusal;

  const bool checked = poison || (verify_every != 0 && ++taken % verify_every == 0);
  Snapshot before;
  if (checked) {
    lazy_light().settle_channels(memory, top, kMaxItemVertices, kMaxItemVertices);
    before.registers = r;
    before.memory.assign(memory, memory + kVu1Qwords * 16u);
  }
  if (program != nullptr) leave_lit_channels(memory, top, *program, item);
  leave_state(r, memory, top, stub, item);
  if (checked) verify(entry, original, before, item, kicks_state, r, memory, poison);
  CourseWorkerCounters &counters = course_worker_counters();
  if (kicks_state) {
    ps2::vu::kick(1, top + 0xD9u);
    ++counters.state_packets;
  }
  counters.draws_nothing += item.record.draws_nothing;
  if (program != nullptr) {
    ++counters.lit_items;
    counters.lit_vertices += item.record.vertex_count;
  }
  gt4::mtvu::worker_course_item(&item, item.bytes());
  return CourseRefusal::none;
}

RunStatus run_stub(std::uint32_t entry, ProgramFunction original, Vu0Regs &r, std::uint8_t *memory, RunContext &context) {
  static const bool census = census_requested();
  if (census) return run_for_census(entry, original, r, memory, context);
  CourseStub stub;
  if (!gt4::mtvu::course_intake() || !decode_course_stub(entry, stub)) return original(r, memory, context);  // off, or off the VU1 worker
  CourseWorkerCounters &counters = course_worker_counters();
  const std::uint32_t top = ps2::vu::top(), itop_program = (ps2::vu::itop() * 8u) & 0x3FFFu;
  const bool track = !stub.dispatches_itop || itop_program == kTrackProgram;
  lazy_light().enter(memory, top);
  std::uint16_t tag = 0;
  std::memcpy(&tag, memory + ((top + 0xC0u) & (kVu1Qwords - 1)) * 16u, 2);
  const std::uint32_t vertices = std::min<std::uint32_t>(tag & 0x7FFFu, kMaxItemVertices);
  const auto count = [&](CourseRefusal refusal) {
    const std::size_t why = static_cast<std::size_t>(refusal);
    (track ? counters.items : counters.car_items)[why] += 1;
    (track ? counters.vertices : counters.car_vertices)[why] += tag & 0x7FFFu;
  };
  const auto run_microcode = [&] {
    lazy_light().settle_channels(memory, top, kMaxItemVertices, kMaxItemVertices);
    return original(r, memory, context);
  };
  if (!(track ? track_requested() : cars_requested())) {
    count(CourseRefusal::other_program);
    return run_microcode();
  }
  if (track) {
    lazy_light().settle_channels(memory, top, vertices, vertices);
    const CourseRefusal refusal = take_item(entry, original, stub, nullptr, stub.kicks_state, r, memory);
    count(refusal);
    return refusal == CourseRefusal::none ? RunStatus::Completed : run_microcode();
  }

  static const bool light_in_microcode = [] {  // GT4_COREGS3_CAR_LIGHT=0, to measure what the shader's lighting is worth
    const char *value = std::getenv("GT4_COREGS3_CAR_LIGHT");
    return value != nullptr && std::strcmp(value, "0") == 0;
  }();
  ItemProgram program;
  if (!light_in_microcode && decode_item_program(itop_program, program) && lights_on_graphics_card(program.lighting)) {
    lazy_light().settle_channels(memory, top, vertices, normals_read(program.lighting, vertices));
    const CourseRefusal refusal = take_item(entry, original, stub, &program, stub.kicks_state, r, memory);
    if (refusal == CourseRefusal::none) {
      count(refusal);
      return RunStatus::Completed;
    }
  }

  // The stub loads the constants, and the program converts and lights the item in place.
  const RunStatus status = run_microcode();
  if (status != RunStatus::Completed) {
    count(CourseRefusal::not_ready);
    return status;
  }
  run_chain(true);
  if (ps2::vu::g_chained < 0) {  // 0x16F8 ends without an output loop when its light is off
    count(CourseRefusal::none);
    return RunStatus::Completed;
  }
  const std::uint32_t loop = static_cast<std::uint32_t>(ps2::vu::g_chained);
  CourseStub converted = stub;
  converted.dispatches_itop = false;
  converted.loads_constants = false;
  ps2::vu::g_chained = -1;
  const CourseRefusal refusal = take_item(loop, nullptr, converted, nullptr, stub.kicks_state, r, memory);
  count(refusal);
  if (refusal != CourseRefusal::none) ps2::vu::g_chained = loop;  // the runtime goes on with the microcode
  return RunStatus::Completed;
}

}  // namespace
}  // namespace gt4::coregs3::course

namespace gt4::vugen::generated {

#define GT4_COURSE_STUB(entry, function)                                                                          \
  RunStatus function(ps2::Vu0Regs &r, std::uint8_t *memory, RunContext &context);                                 \
  RunStatus gt4_course_stub_##entry(ps2::Vu0Regs &r, std::uint8_t *memory, RunContext &context) {                 \
    return gt4::coregs3::course::run_stub(0x##entry##u, &function, r, memory, context);                           \
  }
#include "course_stub_list.hpp"
#undef GT4_COURSE_STUB

}  // namespace gt4::vugen::generated
