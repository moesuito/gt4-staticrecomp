// TASK-090 CoreGS 3.0, course cutover step 2: the buffers of the track program on the graphics card.
//
// The records below are the C++ twins of native/hw_gs/shaders/coregs3_course.comp, plus the code that packs items into
// them and the comparison of the shader's output with the CPU reference (coregs3_course_program.hpp). No Vulkan here.
#pragma once

#include "coregs3_course_program.hpp"

#include <algorithm>
#include <cstddef>
#include <random>

namespace gt4::coregs3::course {

inline constexpr std::uint32_t kMaxItemVertices = 64;  // the positions of an item end at TOP+0x40
// An item whose lighting reads normals has them after its vertices, float, two to a GpuCourseInput; one routine also reads the
// normal after the last.
inline constexpr std::uint32_t kMaxItemInputs = kMaxItemVertices + (kMaxItemVertices + 2) / 2;

struct GpuCourseInput {
  std::array<std::uint32_t, 3> position{};  // CourseVertexInput::position
  std::array<std::uint32_t, 2> uv{};
  std::uint32_t rgba = 0;                   // the low byte of the four lanes: all the GS reads
};

struct GpuCourseItem {
  std::uint32_t first_vertex = 0;  // of its input and of its output
  std::uint32_t vertex_count = 0;
  std::uint32_t constants = 0;
  std::uint32_t program = 0;       // bits 0..2 CourseOutput, bit 3 the input is float already, bits 4..7 ItemLighting
  std::array<std::uint32_t, 2> strip_start{};
  std::uint32_t first_index = 0;
  std::uint32_t xy_offset = 0;     // XYOFFSET, 12.4, x | y << 16
  std::uint32_t scissor_x = 0;     // SCISSOR in pixels, inclusive: x0 | x1 << 16; read with kFrontEndCull only
  std::uint32_t scissor_y = 0;     // y0 | y1 << 16
  std::uint32_t flags = 0;         // CourseItemFlag
  std::uint32_t light = 0;         // index into `constants` of the light block: two entries, sixteen qwords
};
// Inside CoreGS 2.0 the shader also does what the GS front end does to a strip it parses (FrontEnd::ShouldDraw and the
// parser's Q rule), so the graphics card receives exactly the triangles, in the order, of the ordinary path.
enum CourseItemFlag : std::uint32_t {
  kFrontEndCull = 1u,   // leave out the triangles the front end leaves out
  kCullUncovered = 2u,  // ... and those without a pixel centre (1x only, FrontEndOptions::cullUncovered)
  // Write the triangles as three whole vertices each, from place first_index of the vertex buffer, and no indices. The ordinary
  // path draws such a list, and only the same list interpolates to the same last bit: at 1x CoreGS 2.0 takes depth from a
  // varying, and passes that must tie in depth do not when one of them is indexed.
  kTriangleList = 4u,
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

static_assert(sizeof(GpuCourseInput) == 24 && sizeof(GpuCourseItem) == 48 && sizeof(GpuCourseVertex) == 32 &&
              sizeof(GpuCourseDraw) == 32 && sizeof(CourseConstants) == 128);

// What the front end asks of a triangle: SCISSOR in pixels (inclusive), XYOFFSET in 12.4.
struct CourseWindow {
  std::int32_t offset_x = 0, offset_y = 0;
  std::int32_t x0 = 0, y0 = 0, x1 = -1, y1 = -1;
  bool cull_uncovered = true;
};
struct CourseRect {
  std::int32_t x0 = 0, y0 = 0, x1 = -1, y1 = -1;  // pixels, inclusive
};
// FrontEnd::ShouldDraw for a triangle, from the 16-bit window coordinates of its three XYZF2 (before XYOFFSET). The twin of
// front_end_draws in the shader. `rect` is the front end's rectangle of the primitive.
inline bool front_end_draws(const CourseWindow &window, const std::uint32_t (&x)[3], const std::uint32_t (&y)[3], CourseRect &rect) {
  std::int32_t px[3], py[3];
  for (int i = 0; i < 3; ++i) {
    px[i] = static_cast<std::int32_t>(x[i] & 0xFFFFu) - window.offset_x;
    py[i] = static_cast<std::int32_t>(y[i] & 0xFFFFu) - window.offset_y;
  }
  if (window.x1 < window.x0 || window.y1 < window.y0) return false;
  if ((px[0] == px[1] && py[0] == py[1]) || (px[0] == px[2] && py[0] == py[2]) || (px[1] == px[2] && py[1] == py[2])) return false;
  const std::int32_t low_x = std::min({px[0], px[1], px[2]}), high_x = std::max({px[0], px[1], px[2]});
  const std::int32_t low_y = std::min({py[0], py[1], py[2]}), high_y = std::max({py[0], py[1], py[2]});
  if (high_x < window.x0 * 16 - 8 || low_x > window.x1 * 16 + 8 || high_y < window.y0 * 16 - 8 || low_y > window.y1 * 16 + 8) return false;
  // The first and last pixel centres inside the box; without one, at scale, the pixels the box touches.
  std::int32_t left = (low_x + 15) >> 4, right = (high_x - 1) >> 4, top = (low_y + 15) >> 4, bottom = (high_y - 1) >> 4;
  if (left > right || top > bottom) {
    if (window.cull_uncovered) return false;
    left = low_x >> 4;
    top = low_y >> 4;
    right = std::max(right, left);
    bottom = std::max(bottom, top);
  }
  rect = {std::max(left, window.x0), std::max(top, window.y0), std::min(right, window.x1), std::min(bottom, window.y1)};
  return rect.x0 <= rect.x1 && rect.y0 <= rect.y1;
}

// What the CPU learns from the triangles of items it does not transform for the graphics card: the GS front end ends a batch
// at a vertex without ADC, and rounds S, T and Q of a batch whose drawn Z are all equal.
struct CourseDepths {
  bool closes = false;   // a vertex without ADC was seen, drawn or not
  bool any = false;      // a drawn triangle was seen
  bool varies = false;   // two of the drawn triangles' vertices differ in Z; the scan stops here
  std::uint32_t first = 0;
};

// Items in submission order, packed for the shader. An item owns (vertex_count - 2) * 3 index places, enough for every
// triangle the GS could draw from it, so no item waits for another to know where its indices go.
struct GpuCourseBatch {
  std::vector<GpuCourseItem> items;
  std::vector<GpuCourseInput> vertices;
  std::vector<CourseConstants> constants;  // of the draws, and the light blocks
  std::uint32_t index_places = 0;
  std::uint32_t last_constants = 0, last_light = 0;  // plus one; the next item often has the same

  void clear() {
    items.clear();
    vertices.clear();
    constants.clear();
    index_places = last_constants = last_light = 0;
  }
  std::uint32_t place_constants(const CourseConstants &item_constants);  // returns their index
  std::uint32_t place_light(const Qword *light, std::uint32_t qwords);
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
