// TASK-090 CoreGS 3.0, course cutover step 3: what stands in the VU1 program table for the 24 track stubs (48 entries).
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
// Nothing else a course loop writes is read by a program that starts after it: scripts/coregs3_bench/vu1_liveness.py on the
// microcode, and runs with garbage in everything else (GT4_COREGS3_COURSE_POISON=1).
#include "coregs3_course_item.hpp"
#include "mtvu_runtime.hpp"
#include "vu_recomp_contract.hpp"

#include <bit>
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
  if (stub.dispatches_itop) convert_item_in_place(memory, top, item);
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

// ---- GT4_COREGS3_COURSE_VERIFY=N and GT4_COREGS3_COURSE_POISON=1 -----------------------------------------------------

struct Snapshot {
  Vu0Regs registers;
  std::vector<std::uint8_t> memory;
};

// The GIF packet of an item as VU1 kicks it, from the CPU reference. Lane w of the STQ qword is not part of the format.
std::vector<Qword> packet_of(const CourseItemRead &item, std::size_t &polygons, std::string &error) {
  CourseResult result;
  std::vector<Qword> packet(1);
  if (!run_course_record(item.record, item.vertices.data(), result, error)) return {};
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

// Runs the microcode on a copy of the state the item started from and compares everything it leaves and emits. `r` and
// `memory` hold the native result on entry and on return; with `poison`, whatever the microcode changed and the native path does
// not reproduce is then filled with garbage, so that a later program that reads it shows.
void verify(std::uint32_t entry, ProgramFunction original, const Snapshot &before, const CourseItemRead &item, const CourseStub &stub,
            Vu0Regs &r, std::uint8_t *memory, bool poison) {
  CourseWorkerCounters &counters = course_worker_counters();
  ++counters.verified;
  const Vu0Regs native = r;
  const std::vector<std::uint8_t> native_memory(memory, memory + kVu1Qwords * 16u);
  const std::uint32_t top = ps2::vu::top();

  r = before.registers;
  std::memcpy(memory, before.memory.data(), before.memory.size());
  std::vector<std::vector<std::uint8_t>> kicks;
  gt4::mtvu::set_path1_capture(&kicks);
  RunContext context{gt4::vugen::kInterpreterInstructionBudget, 0};
  const std::int64_t chained = ps2::vu::g_chained;
  ps2::vu::g_chained = -1;
  if (original(r, memory, context) == RunStatus::BudgetExhausted) ps2::vu::g_chained = context.resume_pc;
  while (ps2::vu::g_chained >= 0) {
    const std::uint32_t pc = static_cast<std::uint32_t>(ps2::vu::g_chained);
    ps2::vu::g_chained = -1;
    ps2::vu::run_entry(1, pc);
  }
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
      std::memcpy(&mine, native_memory.data() + q * 16 + lane * 4, 4);
      std::memcpy(&theirs, memory + q * 16 + lane * 4, 4);
      if (mine != theirs) report_difference(entry, "memory word", q * 4 + lane, mine, theirs);
    }
  }
  std::size_t polygons = 0;
  std::string error;
  std::vector<Qword> expected = packet_of(item, polygons, error);
  const std::size_t lead = stub.kicks_state ? 1u : 0u;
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
        const std::uint32_t mine = expected[q][lane], theirs = colour ? kicked[lane] & 0xFFu : kicked[lane];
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

RunStatus run_stub(std::uint32_t entry, ProgramFunction original, Vu0Regs &r, std::uint8_t *memory, RunContext &context) {
  static const std::uint64_t verify_every = switch_number("GT4_COREGS3_COURSE_VERIFY");
  static const bool poison = switch_number("GT4_COREGS3_COURSE_POISON") != 0;
  if (!gt4::mtvu::course_intake()) return original(r, memory, context);  // off, or off the VU1 worker
  CourseStub stub;
  if (!decode_course_stub(entry, stub)) return original(r, memory, context);
  CourseWorkerCounters &counters = course_worker_counters();
  const std::uint32_t top = ps2::vu::top();
  CourseItemRead item;
  CourseRefusal refusal = CourseRefusal::none;
  if (stub.dispatches_itop && ((ps2::vu::itop() * 8u) & 0x3FFFu) != kTrackProgram) refusal = CourseRefusal::other_program;
  else if (!course_consumer()) refusal = CourseRefusal::not_ready;
  else refusal = read_course_item(memory, top, stub, held_constants(r), item);
  std::uint16_t tag = 0;
  std::memcpy(&tag, memory + ((top + 0xC0u) & (kVu1Qwords - 1)) * 16u, 2);
  counters.items[static_cast<std::size_t>(refusal)] += 1;
  counters.vertices[static_cast<std::size_t>(refusal)] += tag & 0x7FFFu;
  if (refusal == CourseRefusal::fog) note_refused_fog(item.record.constants);
  if (refusal != CourseRefusal::none) return original(r, memory, context);

  const bool checked = poison || (verify_every != 0 && counters.items[0] % verify_every == 0);
  Snapshot before;
  if (checked) {
    before.registers = r;
    before.memory.assign(memory, memory + kVu1Qwords * 16u);
  }
  leave_state(r, memory, top, stub, item);
  if (checked) verify(entry, original, before, item, stub, r, memory, poison);
  if (stub.kicks_state) {
    ps2::vu::kick(1, top + 0xD9u);
    ++counters.state_packets;
  }
  counters.draws_nothing += item.record.draws_nothing;
  gt4::mtvu::worker_course_item(&item, item.bytes());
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
