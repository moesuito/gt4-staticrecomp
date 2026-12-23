// TASK-090 CoreGS 3.0, course cutover step 2: the buffers of the track program on the graphics card.
//
// The records below are the C++ twins of native/hw_gs/shaders/coregs3_course.comp, plus the code that packs items into
// them and the comparison of the shader's output with the CPU reference (coregs3_course_program.hpp). No Vulkan here.
#pragma once

#include "coregs3_course_program.hpp"

#include <cstddef>
#include <random>

namespace gt4::coregs3::course {

inline constexpr std::uint32_t kMaxItemVertices = 64;  // the positions of an item end at TOP+0x40

struct GpuCourseInput {
  std::array<std::uint32_t, 3> position{};  // CourseVertexInput::position
  std::array<std::uint32_t, 2> uv{};
  std::uint32_t rgba = 0;                   // the low byte of the four lanes: all the GS reads
};

struct GpuCourseItem {
  std::uint32_t first_vertex = 0;  // of its input and of its output
  std::uint32_t vertex_count = 0;
  std::uint32_t constants = 0;
  std::uint32_t program = 0;       // bits 0..2 CourseOutput, bit 3 the input is float already
  std::array<std::uint32_t, 2> strip_start{};
  std::uint32_t first_index = 0;
  std::uint32_t xy_offset = 0;     // XYOFFSET, 12.4, x | y << 16
};

// CoreGS 2.0's vertex record, gpu::GpuVertex, as words. Byte 29 (`pad` there) holds the cull reason and ADC.
struct GpuCourseVertex {
  std::uint32_t s = 0, t = 0, rgba = 0, q = 0, xy = 0, z = 0, uv = 0, fog_flags = 0;

  std::uint32_t x() const { return xy & 0xFFFFu; }
  std::uint32_t y() const { return xy >> 16; }
  std::uint32_t fog() const { return fog_flags & 0xFFu; }
  CourseCull cull() const { return static_cast<CourseCull>((fog_flags >> 8) & 7u); }
  bool adc() const { return ((fog_flags >> 15) & 1u) != 0; }
};

// One per item: a VkDrawIndexedIndirectCommand, then the triangles left to the CPU clipper.
struct GpuCourseDraw {
  std::uint32_t index_count = 0, instance_count = 0, first_index = 0, vertex_offset = 0, first_instance = 0;
  std::uint32_t clipped_count = 0;
  std::array<std::uint32_t, 2> clipped{};  // one bit per vertex that ends such a triangle
};

static_assert(sizeof(GpuCourseInput) == 24 && sizeof(GpuCourseItem) == 32 && sizeof(GpuCourseVertex) == 32 &&
              sizeof(GpuCourseDraw) == 32 && sizeof(CourseConstants) == 128);

// Items in submission order, packed for the shader. An item owns (vertex_count - 2) * 3 index places, enough for every
// triangle the GS could draw from it, so no item waits for another to know where its indices go.
struct GpuCourseBatch {
  std::vector<GpuCourseItem> items;
  std::vector<GpuCourseInput> vertices;
  std::vector<CourseConstants> constants;
  std::uint32_t index_places = 0;

  void clear();
  // False, with the reason, for what run_course_program refuses and for more than kMaxItemVertices vertices.
  bool append(const CourseConstants &item_constants, const CourseStub &stub, std::span<const CourseVertexInput> input,
              std::span<const std::uint32_t> strip_lengths, std::uint32_t xy_offset, std::string &error);
};

struct GpuCourseOutput {
  std::vector<GpuCourseVertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<GpuCourseDraw> draws;
};

// Equal vertices per field, and what the index lists and the clipper marks say. No tolerance anywhere.
struct GpuCourseFields {
  std::uint64_t items = 0, exact_items = 0, vertices = 0, exact_vertices = 0;
  std::uint64_t x = 0, y = 0, z = 0, fog = 0, adc = 0, rgba = 0, s = 0, t = 0, q = 0, cull = 0;
  std::uint64_t index_lists = 0;      // items whose draw command and packed triangles are the GS's, in its order
  std::uint64_t triangles = 0;        // drawn, by the reference
  std::uint64_t clip_marks = 0;       // items whose clipper marks are the reference's
  std::uint64_t clipped = 0, clip_items = 0;  // triangles left to the CPU, and the items that hold them
  bool exact() const { return exact_items == items; }
};

// Compares one item of a batch. `first_difference` gets a line about the first difference it finds, if still empty.
void compare_course_item(const GpuCourseBatch &batch, std::size_t item, const GpuCourseOutput &output,
                         const CourseResult &expected, GpuCourseFields &fields, std::string &first_difference);

// A made-up item for tests, without game data. `number` walks the six loops, the two input kinds and the cases below.
struct RandomCourseItem {
  CourseConstants constants;
  CourseStub stub;
  std::vector<CourseVertexInput> vertices;
  std::vector<std::uint32_t> strips;
  std::uint32_t xy_offset = 0;
};
enum class RandomCourseCase : std::uint8_t {
  camera = 0,      // a camera-like matrix with triangles around the frustum's planes, repeated points among them
  near_eye,        // w around zero: negative, zero and tiny
  wide,            // no viewport limits: X and Y leave 16 bits, Z and the fog saturate
  tiny,            // products and sums around the smallest normal value
  raw_bits,        // any bit pattern: denormals, infinities, NaNs, the largest values
};
inline constexpr std::uint32_t kRandomCourseCases = 5;
const char *random_course_case_name(RandomCourseCase kind) noexcept;
RandomCourseItem random_course_item(std::uint32_t number, std::mt19937 &random);

}  // namespace gt4::coregs3::course
