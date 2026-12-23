#include "coregs3_course_batch.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>

namespace gt4::coregs3::course {

std::uint32_t GpuCourseBatch::place_constants(const CourseConstants &item_constants) {
  if (last_constants == 0 || !(constants[last_constants - 1] == item_constants)) {
    constants.push_back(item_constants);
    last_constants = static_cast<std::uint32_t>(constants.size());
  }
  return last_constants - 1;
}

std::uint32_t GpuCourseBatch::place_light(const Qword *light, std::uint32_t qwords) {
  std::array<CourseConstants, 2> block{};
  static_assert(sizeof block == 16 * sizeof(Qword));
  std::memcpy(block.data(), light, qwords * sizeof(Qword));
  if (last_light == 0 || !(constants[last_light - 1] == block[0]) || !(constants[last_light] == block[1])) {
    constants.insert(constants.end(), block.begin(), block.end());
    last_light = static_cast<std::uint32_t>(constants.size()) - 1;
  }
  return last_light - 1;
}

bool GpuCourseBatch::append(const CourseConstants &item_constants, const CourseStub &stub,
                            std::span<const CourseVertexInput> input, std::span<const std::uint32_t> strip_lengths,
                            std::uint32_t xy_offset, std::string &error) {
  if (input.size() < 3 || input.size() > kMaxItemVertices) {
    error = "an item has 3 to 64 vertices";
    return false;
  }
  GpuCourseItem item;
  std::size_t at = 0;
  for (const std::uint32_t length : strip_lengths) {
    if (length < 3 || at + length > input.size()) {
      error = "the strips do not fit the vertices";
      return false;
    }
    item.strip_start[at / 32] |= 1u << (at % 32);
    at += length;
  }
  if (at != input.size()) {
    error = "the strips do not cover the vertices";
    return false;
  }
  item.first_vertex = static_cast<std::uint32_t>(vertices.size());
  item.vertex_count = static_cast<std::uint32_t>(input.size());
  item.constants = place_constants(item_constants);
  item.program = static_cast<std::uint32_t>(stub.output) | (stub.dispatches_itop ? 0u : 8u);
  item.first_index = index_places;
  item.xy_offset = xy_offset;
  items.push_back(item);
  index_places += (item.vertex_count - 2) * 3;
  for (const CourseVertexInput &vertex : input) {
    GpuCourseInput packed{vertex.position, vertex.uv, 0};
    for (std::size_t lane = 0; lane < 4; ++lane) packed.rgba |= (vertex.colour[lane] & 0xFFu) << (8 * lane);
    vertices.push_back(packed);
  }
  return true;
}

void compare_course_item(const GpuCourseBatch &batch, std::size_t index, const GpuCourseOutput &output,
                         const CourseResult &expected, GpuCourseFields &fields, std::string &first_difference) {
  const GpuCourseItem &item = batch.items[index];
  const GpuCourseDraw &draw = output.draws[index];
  bool exact = true;
  const auto differs = [&](const char *what, std::size_t at, std::uint32_t wanted, std::uint32_t got) {
    exact = false;
    if (!first_difference.empty()) return;
    char line[160];
    std::snprintf(line, sizeof line, "item %zu (%s, %s input) vertex %zu: %s is %08X, the reference has %08X", index,
                  course_output_name(static_cast<CourseOutput>(item.program & 7u)), (item.program & 8u) != 0 ? "float" : "integer",
                  at, what, got, wanted);
    first_difference = line;
  };
  std::vector<std::uint32_t> triangles;
  std::array<std::uint32_t, 2> clipped{};
  std::uint32_t clipped_count = 0;
  for (std::uint32_t v = 0; v < item.vertex_count; ++v) {
    const CourseVertex &want = expected.strip[v];
    const GpuCourseVertex &got = output.vertices[item.first_vertex + v];
    bool vertex_exact = true;
    const auto field = [&](std::uint64_t &counter, const char *name, std::uint32_t wanted, std::uint32_t value) {
      if (wanted == value) {
        counter += 1;
      } else {
        vertex_exact = false;
        differs(name, v, wanted, value);
      }
    };
    std::uint32_t rgba = 0;
    for (std::size_t lane = 0; lane < 4; ++lane) rgba |= (want.rgba[lane] & 0xFFu) << (8 * lane);
    field(fields.x, "X", (want.x() - item.xy_offset) & 0xFFFFu, got.x());
    field(fields.y, "Y", (want.y() - (item.xy_offset >> 16)) & 0xFFFFu, got.y());
    field(fields.z, "Z", want.z(), got.z);
    field(fields.fog, "fog", want.fog(), got.fog());
    field(fields.adc, "ADC", want.adc() ? 1u : 0u, got.adc() ? 1u : 0u);
    field(fields.rgba, "RGBA", rgba, got.rgba);
    field(fields.s, "S", want.stq[0], got.s);
    field(fields.t, "T", want.stq[1], got.t);
    field(fields.q, "Q", want.stq[2], got.q);
    field(fields.cull, "the cull reason", static_cast<std::uint32_t>(want.cull), static_cast<std::uint32_t>(got.cull()));
    fields.vertices += 1;
    if (vertex_exact) fields.exact_vertices += 1;
    // The GS draws at every vertex without ADC once it holds three; the queue is empty at the start of a packet.
    if (v >= 2 && !want.adc())
      for (std::uint32_t corner = 0; corner < 3; ++corner) triangles.push_back(item.first_vertex + v - 2 + corner);
    if (want.cull == CourseCull::clipped) {
      clipped[v / 32] |= 1u << (v % 32);
      clipped_count += 1;
    }
  }
  const bool same_list = draw.index_count == triangles.size() && draw.instance_count == 1 && draw.first_index == item.first_index &&
                         draw.vertex_offset == 0 && draw.first_instance == 0 &&
                         std::equal(triangles.begin(), triangles.end(), output.indices.begin() + item.first_index);
  if (same_list) fields.index_lists += 1;
  else differs("the index count", 0, static_cast<std::uint32_t>(triangles.size()), draw.index_count);
  const bool same_marks = draw.clipped == clipped && draw.clipped_count == clipped_count;
  if (same_marks) fields.clip_marks += 1;
  else differs("the clipper count", 0, clipped_count, draw.clipped_count);
  fields.triangles += triangles.size() / 3;
  fields.clipped += clipped_count;
  fields.clip_items += clipped_count != 0 ? 1 : 0;
  fields.items += 1;
  if (exact) fields.exact_items += 1;
}

const char *random_course_case_name(RandomCourseCase kind) noexcept {
  switch (kind) {
  case RandomCourseCase::camera: return "camera";
  case RandomCourseCase::near_eye: return "near the eye";
  case RandomCourseCase::wide: return "wide";
  case RandomCourseCase::tiny: return "tiny";
  case RandomCourseCase::raw_bits: return "raw bits";
  }
  return "?";
}

RandomCourseItem random_course_item(std::uint32_t number, std::mt19937 &random) {
  RandomCourseItem item;
  item.stub.output = static_cast<CourseOutput>(number % 6);
  item.stub.dispatches_itop = (number / 6) % 2 == 0;
  item.stub.loads_constants = true;
  const auto kind = static_cast<RandomCourseCase>((number / 12) % kRandomCourseCases);

  const auto between = [&](int low, int high) { return static_cast<int>(random() % static_cast<unsigned>(high - low + 1)) + low; };
  const auto real = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() & 0xFFFFFFu) / 16777216.0f; };
  const auto bits = [](float x, float y, float z, float w) {
    return Qword{std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y), std::bit_cast<std::uint32_t>(z),
                 std::bit_cast<std::uint32_t>(w)};
  };
  // Random sign and mantissa with an exponent in a range; mantissas of all zeros and all ones are frequent.
  const auto lane = [&](int low, int high) {
    std::uint32_t mantissa = random() & 0x7FFFFFu;
    if (const int shape = between(0, 7); shape < 2) mantissa = shape == 0 ? 0u : 0x7FFFFFu - (random() & 1u);
    return (random() & 0x80000000u) | (static_cast<std::uint32_t>(between(low, high)) << 23) | mantissa;
  };
  const auto lanes = [&](int low, int high) { return Qword{lane(low, high), lane(low, high), lane(low, high), lane(low, high)}; };

  // The camera of course_oracle/oracle.cpp: x and y scaled, w = depth, z = a * depth + b, slightly rotated.
  const float near_plane = real(20, 200), far_plane = near_plane * real(4, 40), depth = far_plane / (far_plane - near_plane);
  const float tilt = real(-0.3f, 0.3f), s = real(0.5f, 3.0f), fog_floor = real(0, 255);
  CourseConstants &c = item.constants;
  c.column = {bits(s, tilt * s, tilt * depth, tilt), bits(-tilt, s, -tilt * depth, -tilt),
              bits(real(-0.2f, 0.2f), real(-0.2f, 0.2f), 2 * depth - 1, 1.0f),
              bits(real(-50, 50), real(-50, 50), -2 * depth * near_plane, real(-1, 1))};
  c.scale = bits(320, -224, -8388095.5f, 255 - fog_floor);
  c.offset = bits(2048, 2048, 8388096.5f, fog_floor + 0.1f);
  c.limit = {0x7FFFFFFFu, 0x7FFFFFFFu, 0x7FFFFFFFu, std::bit_cast<std::uint32_t>(real(0, far_plane))};
  c.guard = bits(0.5f, 0.5f, 1, 1);

  const std::uint32_t count = static_cast<std::uint32_t>(between(0, 9) == 0 ? 64 : between(3, 64));
  for (std::uint32_t left = count; left != 0;) {
    std::uint32_t length = static_cast<std::uint32_t>(between(0, 5) == 0 ? between(3, 64) : between(3, 12));
    if (length > left || left - length < 3) length = left;
    item.strips.push_back(length);
    left -= length;
  }
  int spread = between(0, 3) == 0 ? 8000 : between(50, 1500);
  int cx = between(-600, 600), cy = between(-600, 600), cz = between(-300, 1500);
  switch (kind) {
  case RandomCourseCase::camera: break;
  case RandomCourseCase::near_eye:
    // w = the third input lane, so it is zero and negative for whole numbers.
    c.column = {bits(s, 0, 0, 0), bits(0, s, 0, 0), bits(0, 0, 2 * depth - 1, 1), bits(0, 0, -2 * depth * near_plane, 0)};
    cz = 0;
    spread = between(1, 6);
    break;
  case RandomCourseCase::wide:
    c.scale = bits(real(-1e5f, 1e5f), real(-1e5f, 1e5f), real(-1e12f, 1e12f), real(-1e4f, 1e4f));
    c.offset = bits(real(-1e5f, 1e5f), real(-1e5f, 1e5f), real(-1e12f, 1e12f), real(-1e4f, 1e4f));
    break;
  case RandomCourseCase::tiny:
    c.column = {lanes(1, 24), lanes(1, 24), lanes(1, 24), lanes(1, 24)};
    c.scale = lanes(1, 30);
    c.offset = lanes(1, 30);
    c.limit = lanes(1, 254);
    c.guard = lanes(100, 127);
    break;
  case RandomCourseCase::raw_bits:
    for (Qword *q : {&c.column[0], &c.column[1], &c.column[2], &c.column[3], &c.scale, &c.offset, &c.limit, &c.guard}) *q = lanes(0, 255);
    break;
  }
  for (std::uint32_t v = 0; v < count; ++v) {
    CourseVertexInput vertex;
    vertex.position = {static_cast<std::uint32_t>(cx + between(-spread, spread)), static_cast<std::uint32_t>(cy + between(-spread, spread)),
                       static_cast<std::uint32_t>(cz + between(-spread, spread))};
    vertex.uv = {static_cast<std::uint32_t>(between(-32768, 32767)), static_cast<std::uint32_t>(between(-32768, 32767))};
    if (kind == RandomCourseCase::raw_bits && item.stub.dispatches_itop) {  // integers of every size
      for (std::uint32_t &value : vertex.position) value = static_cast<std::uint32_t>(static_cast<std::int32_t>(random()) >> between(0, 31));
      for (std::uint32_t &value : vertex.uv) value = static_cast<std::uint32_t>(static_cast<std::int32_t>(random()) >> between(0, 31));
    }
    if (!item.stub.dispatches_itop) convert_course_input(vertex);
    if (!item.stub.dispatches_itop && (kind == RandomCourseCase::raw_bits || kind == RandomCourseCase::tiny)) {
      const int high = kind == RandomCourseCase::tiny ? 128 : 255, low = kind == RandomCourseCase::tiny ? 80 : 0;
      for (std::uint32_t &value : vertex.position) value = lane(low, high);
      for (std::uint32_t &value : vertex.uv) value = lane(low, high);
    }
    vertex.colour = {random(), random(), random(), random()};
    // A repeated point makes triangles without area.
    if (v >= 2 && between(0, 11) == 0) vertex.position = item.vertices[v - static_cast<std::uint32_t>(between(1, 2))].position;
    item.vertices.push_back(vertex);
  }
  item.xy_offset = between(0, 1) == 0 ? 0u : random();
  return item;
}

}  // namespace gt4::coregs3::course
