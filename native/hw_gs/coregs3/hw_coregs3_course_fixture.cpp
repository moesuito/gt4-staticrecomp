// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// hw_coregs3_course_gpu: the track program of shaders/coregs3_course.comp against its CPU reference on made-up items, with
// no tolerance, on every Vulkan device of the machine. Exit 77 (skipped) without one.
#include "hw_coregs3_course.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

using namespace gt4::coregs3::course;
using gt4::hw::coregs3::CourseCheck;
using gt4::hw::coregs3::CourseGpu;
using gt4::hw::coregs3::CourseShader;

int g_failures = 0;
void check(bool ok, const std::string &what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what.c_str());
    ++g_failures;
  }
}

constexpr std::uint32_t kItems = 6000;  // 100 of each loop, input kind and case

std::vector<RandomCourseItem> made_up_items() {
  std::mt19937 random(90);
  std::vector<RandomCourseItem> items;
  for (std::uint32_t n = 0; n < kItems; ++n) items.push_back(random_course_item(n, random));
  return items;
}

// The items must really hold the edge cases, or an exact result says little.
void test_items(const std::vector<RandomCourseItem> &items) {
  std::array<std::array<std::uint64_t, kCourseCullCount>, 6> culls{};
  std::uint64_t negative_w = 0, zero_w = 0, tiny_q = 0, outside_16_bits = 0, saturated = 0, denormal_input = 0, infinite_input = 0,
                tiny_st = 0, polygons = 0, full_items = 0;
  for (const RandomCourseItem &item : items) {
    CourseResult result;
    std::string error;
    check(run_course_program(item.constants, item.stub, item.vertices, item.strips, result, error), "the reference runs: " + error);
    full_items += item.vertices.size() == kMaxItemVertices ? 1 : 0;
    polygons += result.polygons.size();
    for (std::size_t v = 0; v < result.strip.size(); ++v) {
      const CourseVertex &vertex = result.strip[v];
      culls[static_cast<std::size_t>(item.stub.output)][static_cast<std::size_t>(vertex.cull)] += 1;
      const std::uint32_t q = vertex.stq[2];
      negative_w += (q >> 31) != 0 ? 1 : 0;
      zero_w += (q & 0x7FFFFFFFu) == 0x7F7FFFFFu ? 1 : 0;
      tiny_q += (q & 0x7FFFFFFFu) == 0 ? 1 : 0;
      tiny_st += (vertex.stq[0] & 0x7F800000u) <= 0x00800000u ? 1 : 0;
      outside_16_bits += (vertex.xyzf[0] >> 16) != 0 ? 1 : 0;
      saturated += vertex.xyzf[2] == 0x7FFFFFFFu || vertex.xyzf[2] == 0x80000000u ? 1 : 0;
      if (item.stub.dispatches_itop) continue;
      const std::uint32_t exponent = item.vertices[v].position[0] & 0x7F800000u;
      denormal_input += exponent == 0 && (item.vertices[v].position[0] & 0x7FFFFFu) != 0 ? 1 : 0;
      infinite_input += exponent == 0x7F800000u ? 1 : 0;
    }
  }
  for (std::size_t output = 0; output < culls.size(); ++output) {
    const bool clips = output >= 3, faces = output != 0 && output != 3;
    const auto &row = culls[output];
    check(row[0] != 0 && row[1] != 0 && (row[2] != 0) == clips && (row[3] != 0) == clips && (row[4] != 0) == faces,
          std::string("every cull reason appears in ") + course_output_name(static_cast<CourseOutput>(output)));
  }
  check(negative_w != 0 && zero_w != 0 && tiny_q != 0, "w below zero, zero and huge");
  check(outside_16_bits != 0 && saturated != 0, "X beyond 16 bits, Z beyond 32");
  check(denormal_input != 0 && infinite_input != 0 && tiny_st != 0, "denormal and infinite inputs, results near the smallest value");
  check(polygons != 0 && full_items != 0, "clipper polygons and items of 64 vertices");
}

// The comparison must see a wrong bit in each output.
void test_comparison(CourseGpu &gpu, const std::vector<RandomCourseItem> &items) {
  GpuCourseBatch batch;
  std::vector<CourseResult> expected;
  std::string error, line;
  for (std::size_t i = 0; i < 12; ++i) {
    CourseResult result;
    check(run_course_program(items[i].constants, items[i].stub, items[i].vertices, items[i].strips, result, error) &&
              batch.append(items[i].constants, items[i].stub, items[i].vertices, items[i].strips, items[i].xy_offset, error),
          "a small batch: " + error);
    expected.push_back(std::move(result));
  }
  GpuCourseOutput output;
  if (!gpu.Run(batch, CourseShader::integer, output, error)) return check(false, error);
  std::size_t drawing = 0;
  while (drawing + 1 < output.draws.size() && output.draws[drawing].index_count == 0) ++drawing;
  const auto exact = [&] {
    GpuCourseFields fields;
    for (std::size_t i = 0; i < batch.items.size(); ++i) compare_course_item(batch, i, output, expected[i], fields, line);
    return fields.exact();
  };
  check(exact(), "the small batch is exact: " + line);
  const std::uint32_t vertex = batch.items[drawing].first_vertex, index = batch.items[drawing].first_index;
  for (std::uint32_t *word : {&output.vertices[vertex].s, &output.vertices[vertex].t, &output.vertices[vertex].rgba, &output.vertices[vertex].q,
                              &output.vertices[vertex].xy, &output.vertices[vertex].z, &output.vertices[vertex].fog_flags,
                              &output.indices[index], &output.draws[drawing].index_count, &output.draws[drawing].clipped[1]}) {
    *word ^= 1u;
    check(!exact(), "a wrong bit is seen");
    *word ^= 1u;
  }
}

void test_device(CourseGpu &gpu, const std::vector<RandomCourseItem> &items) {
  for (const CourseShader shader : {CourseShader::float_unit, CourseShader::integer}) {
    const char *name = gt4::hw::coregs3::course_shader_name(shader);
    if (shader == CourseShader::float_unit && !gpu.FloatUnitExact()) {
      std::printf("  %-10s not run: the device does not declare the rounding it needs\n", name);
      continue;
    }
    for (std::uint32_t kind = 0; kind < kRandomCourseCases; ++kind) {
      CourseCheck run(gpu, shader);
      std::string error;
      bool ok = true;
      for (std::uint32_t n = 0; n < items.size() && ok; ++n)
        if ((n / 12) % kRandomCourseCases == kind)
          ok = run.Add(items[n].constants, items[n].stub, items[n].vertices, items[n].strips, items[n].xy_offset, error);
      ok = ok && run.Finish(error);
      const GpuCourseFields &f = run.fields;
      std::printf("  %-10s %-12s %llu of %llu items, %llu of %llu vertices equal\n", name,
                  random_course_case_name(static_cast<RandomCourseCase>(kind)), static_cast<unsigned long long>(f.exact_items),
                  static_cast<unsigned long long>(f.items), static_cast<unsigned long long>(f.exact_vertices),
                  static_cast<unsigned long long>(f.vertices));
      check(ok, error);
      check(f.exact() && f.items == items.size() / kRandomCourseCases, run.first_difference);
    }
  }
}

// Step 4: items whose lighting the shader does too, routine by routine.
void test_lighting(CourseGpu &gpu) {
  for (const CourseShader shader : {CourseShader::float_unit, CourseShader::integer}) {
    if (shader == CourseShader::float_unit && !gpu.FloatUnitExact()) continue;
    std::array<std::vector<CourseItemRead>, kItemLightingCount> items;
    std::mt19937 random(94);
    std::vector<std::uint8_t> memory(kVu1Qwords * 16u);
    for (std::uint32_t n = 0; n < 5400; ++n) {
      const RandomLitItem made = place_random_lit_item(n, random, memory.data());
      CourseItemRead item;
      if (read_lit_item(memory.data(), made.top, made.stub, {}, made.program, item) == CourseRefusal::none)
        items[static_cast<std::size_t>(made.program.lighting)].push_back(item);
    }
    std::printf("  %-10s lighting:", gt4::hw::coregs3::course_shader_name(shader));
    for (std::size_t lighting = 0; lighting < items.size(); ++lighting) {
      if (!lights_on_graphics_card(static_cast<ItemLighting>(lighting))) continue;
      CourseCheck run(gpu, shader);
      std::string error;
      bool ok = true;
      for (const CourseItemRead &item : items[lighting]) ok = ok && run.Add(item, error);
      ok = ok && run.Finish(error);
      const char *name = item_lighting_name(static_cast<ItemLighting>(lighting));
      std::printf(" %s %llu of %llu,", name, static_cast<unsigned long long>(run.fields.exact_items), static_cast<unsigned long long>(run.fields.items));
      check(ok, error);
      check(run.fields.exact() && run.fields.items > 50, std::string(name) + ": " + run.first_difference);
    }
    std::printf(" items equal\n");
  }
}

// Step 3: with kFrontEndCull the index lists hold the triangles CoreGS 2.0's front end would keep (front_end_draws, which
// hw_coregs3_course_front_end compares with the front end itself), and the places after them have no area.
void test_front_end_cull(CourseGpu &gpu, const std::vector<RandomCourseItem> &items) {
  std::mt19937 random(31);
  GpuCourseBatch batch;
  std::vector<CourseResult> expected;
  std::vector<CourseWindow> windows;
  std::string error;
  for (const RandomCourseItem &item : items) {
    RandomCourseItem placed = item;
    if (random() % 2 == 0) placed.constants.offset[0] = placed.constants.offset[1] = 0x45000000u;  // 2048: GT4's centre
    CourseWindow window;
    window.offset_x = 1728 * 16 + static_cast<int>(random() % 16), window.offset_y = 1824 * 16 + static_cast<int>(random() % 16);
    window.x0 = static_cast<int>(random() % 200), window.x1 = window.x0 + static_cast<int>(random() % 600) - 1;
    window.y0 = static_cast<int>(random() % 100), window.y1 = window.y0 + static_cast<int>(random() % 400) - 1;
    if (random() % 2 == 0) window.x0 = window.y0 = 0, window.x1 = 639, window.y1 = 447;
    window.x1 = std::max(window.x1, 0), window.y1 = std::max(window.y1, 0);
    window.cull_uncovered = random() % 2 == 0;
    CourseResult result;
    check(run_course_program(placed.constants, placed.stub, placed.vertices, placed.strips, result, error) &&
              batch.append(placed.constants, placed.stub, placed.vertices, placed.strips,
                           static_cast<std::uint32_t>(window.offset_x) | static_cast<std::uint32_t>(window.offset_y) << 16, error),
          "an item for the front end's cull: " + error);
    GpuCourseItem &packed = batch.items.back();
    packed.scissor_x = static_cast<std::uint32_t>(window.x0) | static_cast<std::uint32_t>(window.x1) << 16;
    packed.scissor_y = static_cast<std::uint32_t>(window.y0) | static_cast<std::uint32_t>(window.y1) << 16;
    packed.flags = kFrontEndCull | (window.cull_uncovered ? kCullUncovered : 0u);
    expected.push_back(std::move(result));
    windows.push_back(window);
  }
  for (const CourseShader shader : {CourseShader::float_unit, CourseShader::integer}) {
    if (shader == CourseShader::float_unit && !gpu.FloatUnitExact()) continue;
    GpuCourseOutput output;
    if (!gpu.Run(batch, shader, output, error)) return check(false, error);
    std::uint64_t kept = 0, left_out = 0, wrong = 0;
    for (std::size_t i = 0; i < batch.items.size(); ++i) {
      const GpuCourseItem &item = batch.items[i];
      std::vector<std::uint32_t> wanted;
      for (std::uint32_t v = 0; v < item.vertex_count; ++v) {
        const std::uint32_t q = expected[i].strip[v].stq[2];
        wrong += output.vertices[item.first_vertex + v].q != (q == 0 ? 0x00800000u : q) ? 1 : 0;
        if (v < 2 || expected[i].strip[v].adc()) continue;
        const CourseVertex *corner = &expected[i].strip[v - 2];
        const std::uint32_t x[3] = {corner[0].x(), corner[1].x(), corner[2].x()}, y[3] = {corner[0].y(), corner[1].y(), corner[2].y()};
        CourseRect rect;
        if (!front_end_draws(windows[i], x, y, rect)) {
          ++left_out;
          continue;
        }
        for (std::uint32_t corner_index = 0; corner_index < 3; ++corner_index) wanted.push_back(item.first_vertex + v - 2 + corner_index);
      }
      kept += wanted.size() / 3;
      wrong += output.draws[i].index_count != wanted.size() ? 1 : 0;
      for (std::uint32_t place = 0; place < (item.vertex_count - 2) * 3; ++place)
        wrong += output.indices[item.first_index + place] != (place < wanted.size() ? wanted[place] : item.first_vertex) ? 1 : 0;
    }
    // The same triangles as whole vertices, which is what CoreGS 2.0 draws.
    GpuCourseBatch list = batch;
    for (GpuCourseItem &item : list.items) item.flags |= kTriangleList;
    GpuCourseOutput whole;
    if (!gpu.Run(list, shader, whole, error)) return check(false, error);
    for (std::size_t i = 0; i < batch.items.size(); ++i) {
      const GpuCourseItem &item = batch.items[i];
      for (std::uint32_t place = 0; place < (item.vertex_count - 2) * 3; ++place) {
        const GpuCourseVertex &got = whole.vertices[item.first_index + place];
        if (place < output.draws[i].index_count) {
          wrong += std::memcmp(&got, &output.vertices[output.indices[item.first_index + place]], sizeof got) != 0 ? 1 : 0;
        } else {
          wrong += got.xy != 0 || got.z != 0 ? 1 : 0;
        }
      }
    }
    std::printf("  %-10s front end cull: %llu triangles kept, %llu left out, %llu wrong\n", gt4::hw::coregs3::course_shader_name(shader),
                static_cast<unsigned long long>(kept), static_cast<unsigned long long>(left_out), static_cast<unsigned long long>(wrong));
    check(wrong == 0 && kept > 1000 && left_out > 1000, "the front end's cull on the graphics card");
  }
}

}  // namespace

int main() {
  const std::vector<RandomCourseItem> items = made_up_items();
  test_items(items);
  std::string error;
  const std::vector<std::string> devices = CourseGpu::Devices(error);
  if (devices.empty()) {
    std::printf("hw_coregs3_course_gpu: skipped (%s)\n", error.c_str());
    return g_failures == 0 ? 77 : 1;
  }
  for (std::size_t device = 0; device < devices.size(); ++device) {
    CourseGpu gpu;
    std::printf("device %zu: %s\n", device, devices[device].c_str());
    if (!gpu.Create(device, error)) {
      check(false, error);
      continue;
    }
    std::printf("  %s\n", gpu.FloatControls().c_str());
    if (device == 0) test_comparison(gpu, items);
    test_device(gpu, items);
    test_front_end_cull(gpu, items);
    test_lighting(gpu);
  }
  std::printf(g_failures == 0 ? "hw_coregs3_course_gpu: all checks passed\n" : "hw_coregs3_course_gpu: %d failures\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
