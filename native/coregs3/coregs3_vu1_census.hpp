// TASK-090 step 4: which VU1 programs a scene runs, how much they draw and what each costs. A measurement, off by default.
//
//   GT4_VU1_CENSUS=<first VBlank>-<last VBlank>   counts the items of the 24 output stubs in that window and prints a table at
//                                                 the end; the game's picture and state do not change, its speed does.
// An item is counted under its ITOP program (0 = a direct stub, which has none) and its output loop. The time is split in the
// program itself (input conversion and lighting) and the output loop with its GIF packet.
#pragma once

#include "coregs3_course_item.hpp"

#include <cstdint>
#include <cstdio>

namespace gt4::coregs3::course {

struct CensusItem {
  std::uint32_t program = 0;           // ITOP * 8, 0 for a direct stub
  CourseOutput output = CourseOutput::two_sided;
  std::uint32_t vertices = 0;
  std::uint32_t prim = 0;
  std::uint64_t program_ns = 0, loop_ns = 0;
  CourseRefusal refusal = CourseRefusal::none;  // what read_course_item says about the input of the output loop
  bool old_positions = false, old_uv = false, old_colours = false;  // the channel still holds what the last item here left
  bool reads_lit = false;                       // ... and a lighting program had written it: the CPU would need its result
};

bool census_requested();
void census_vblank() noexcept;         // EE thread, once per guest VBlank
bool census_counting() noexcept;
void census_note(const CensusItem &item);  // VU1 worker
void print_census(std::FILE *out);

}  // namespace gt4::coregs3::course
