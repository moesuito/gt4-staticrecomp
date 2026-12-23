// TASK-090 CoreGS 3.0, course cutover steps 3 and 4: one item of the track or of a car, taken from VU1 memory at the moment its
// MSCAL would start the microprogram, and the record that travels in its place in the PATH1 stream.
//
// The reader decides whether the graphics card may do the item, reproduces what a later program can see of the skipped one,
// and packs the shader's input (coregs3_course_batch.hpp). No Vulkan and no donor headers. docs/COREGS3-COURSE-CUTOVER.md
// section 9 holds the proof of what is live and the counters.
#pragma once

#include "coregs3_course_batch.hpp"
#include "coregs3_vu1_lighting.hpp"

#include <atomic>
#include <cstdio>

namespace gt4::coregs3::course {

inline constexpr std::uint32_t kTrackProgram = 0x0080u;  // the ITOP dispatch of the track

// The record: this header, then `vertex_count` GpuCourseInput holding float input (the item program's conversion has been applied),
// then the normals and the light block when the graphics card also does the lighting. It is the whole input of the program, so
// the receiver can always run the CPU references instead of the shader.
struct CourseRecord {
  CourseConstants constants;
  std::uint32_t prim = 0;          // PRIM of the item's GIF tag
  std::uint32_t vertex_count = 0;
  std::uint32_t output = 0;        // CourseOutput
  std::uint32_t draws_nothing = 0; // every vertex is beyond the same frustum plane
  std::array<std::uint32_t, 2> strip_start{};
  std::array<std::int32_t, 4> box{};  // 12.4 before XYOFFSET, x0 y0 x1 y1: holds every vertex of every drawn triangle
  std::uint32_t lighting = 0;      // ItemLighting; none: the colours are the item's
  std::uint32_t normal_count = 0;

  std::uint32_t input_count() const { return vertex_count + (normal_count + 1) / 2; }
  std::uint32_t light_qwords() const { return light_block_qwords(static_cast<ItemLighting>(lighting)); }
  std::size_t bytes() const { return sizeof(CourseRecord) + input_count() * sizeof(GpuCourseInput) + light_qwords() * sizeof(Qword); }
};
static_assert(sizeof(CourseRecord) == 176 && sizeof(CourseRecord) % 16 == 0);
inline constexpr std::size_t kMaxCourseRecordBytes = sizeof(CourseRecord) + kMaxItemInputs * sizeof(GpuCourseInput) + sizeof(LightBlock);

// What follows the header, wherever it is.
struct CoursePayload {
  const GpuCourseInput *inputs = nullptr;  // the vertices, then the normals
  const Qword *light = nullptr;
};
CoursePayload payload_after(const CourseRecord &record, const void *first) noexcept;
// Whether the counts of a received header are possible.
bool plausible(const CourseRecord &record) noexcept;

// Why an item keeps the microcode. `none` is the graphics card.
enum class CourseRefusal : std::uint8_t {
  none = 0,
  other_program,  // an item of the switch that is off
  not_ready,      // the renderer does not take course items (yet)
  tag,            // not the PACKED STQ, RGBAQ, XYZF2 Gouraud strip of the track
  strips,         // the strip table does not cover the vertices
  numbers,        // an infinity or a NaN in the constants or in float input
  fog,            // fog constants that would disturb the ADC bit
  clipper,        // a triangle may reach VU1's clipper
  behind_eye,     // a loop without the clipper and a box that reaches the eye's plane
  window,         // the box leaves the 4096-pixel window of XYZF2, where coordinates wrap
  one_depth,      // a textured item whose vertices all get one Z, the sky: the renderer would have to run it on the CPU after all
};
inline constexpr std::size_t kCourseRefusalCount = 11;
const char *course_refusal_name(CourseRefusal refusal) noexcept;

// VU1 data memory: 1024 qwords.
inline constexpr std::uint32_t kVu1Qwords = 1024;

struct CourseItemRead {
  CourseRecord record;
  std::array<GpuCourseInput, kMaxItemInputs + 11> vertices;  // 11 hold the sixteen qwords of the largest light block
  std::size_t bytes() const { return record.bytes(); }
  CoursePayload payload() const { return payload_after(record, vertices.data()); }
};
static_assert(offsetof(CourseItemRead, vertices) == sizeof(CourseRecord) && sizeof(CourseItemRead) >= kMaxCourseRecordBytes);

// Reads the item at qword `top`; `held` are the constants in the registers, used when the stub does not load its own. Changes
// nothing, so a refused item can still run its microcode.
CourseRefusal read_course_item(const std::uint8_t *memory, std::uint32_t top, const CourseStub &stub, const CourseConstants &held,
                               CourseItemRead &out) noexcept;
// The same for an item whose lighting the graphics card does too: `stub` dispatches to `program`. A refusal here only means that
// the microcode has to do the lighting; read_course_item may still take what it leaves.
CourseRefusal read_lit_item(const std::uint8_t *memory, std::uint32_t top, const CourseStub &stub, const CourseConstants &held,
                            const ItemProgram &program, CourseItemRead &out) noexcept;
// 0x1810 in place, as the skipped program leaves it: float x, y, z over the positions and float u, v over the UVs.
void convert_item_in_place(std::uint8_t *memory, std::uint32_t top, const CourseItemRead &item) noexcept;

// The CPU references on a record: the lighting, then the output loop.
bool run_course_record(const CourseRecord &record, const CoursePayload &payload, CourseResult &result, std::string &error);
// The lighting of one vertex of a record.
LitVertex light_record_vertex(const CourseRecord &record, const CoursePayload &payload, const LightBlock &block, std::uint32_t vertex) noexcept;
LightBlock light_block_of(const CourseRecord &record, const CoursePayload &payload) noexcept;

// Appends a record's item to a batch. `item` brings the window and the flags; the rest is filled in.
void append_course_record(GpuCourseBatch &batch, const CourseRecord &record, const CoursePayload &payload, GpuCourseItem item);
// The record an item of a batch was made from, without its box.
CourseRecord record_of(const GpuCourseBatch &batch, const GpuCourseItem &item) noexcept;
CoursePayload payload_of(const GpuCourseBatch &batch, const GpuCourseItem &item) noexcept;

// A made-up item with lighting in a VU1 memory image (16 KiB), for tests: `number` walks the routines the graphics card has, their
// conversions, the output loops and numbers from game-like to any bit pattern.
struct RandomLitItem {
  CourseStub stub;
  ItemProgram program;
  std::uint32_t top = 0;
};
RandomLitItem place_random_lit_item(std::uint32_t number, std::mt19937 &random, std::uint8_t *memory);

// Adds one item to what is known about a batch.
void scan_course_depths(const CourseConstants &constants, const GpuCourseItem &item, const GpuCourseInput *vertices,
                        const CourseWindow &window, CourseDepths &depths);

// GT4_COREGS3_COURSE=1: the track program and the items without a program. GT4_COREGS3_CARS=1: every other item, which are the
// cars, their environment map, the sky and what stands on the track with a light of its own. Each can be measured alone. False,
// with a line on stderr, when a capture or measurement switch needs the PATH1 packets.
bool track_requested();
bool cars_requested();
bool course_requested();  // either
// Set by the renderer once it can draw course items, cleared when it can no longer.
void set_course_consumer(bool ready) noexcept;
bool course_consumer() noexcept;

// Counts of the VU1 worker, read after it stopped.
struct CourseWorkerCounters {
  std::array<std::uint64_t, kCourseRefusalCount> items{}, vertices{};  // [none] = drawn by the graphics card
  std::array<std::uint64_t, kCourseRefusalCount> car_items{}, car_vertices{};  // of the items of GT4_COREGS3_CARS
  std::uint64_t draws_nothing = 0, state_packets = 0;
  std::uint64_t lit_items = 0, lit_vertices = 0;  // of the car items, those whose lighting the graphics card did too
  std::uint64_t settled_values = 0;               // skipped lit values a later program had to be given after all
  std::uint64_t verified = 0, verify_differences = 0, poisoned_lanes = 0;
};
CourseWorkerCounters &course_worker_counters() noexcept;
void print_course_worker_report(std::FILE *out);
void note_refused_fog(const CourseConstants &constants);  // worker thread: prints the first few kinds

}  // namespace gt4::coregs3::course
