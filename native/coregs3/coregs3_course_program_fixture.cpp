// coregs3_course_program.hpp on hand-made vertices. The constants are chosen so that every expected value can be worked
// out on paper: clip = (x, y, 1, z), so a position's third lane is its w, and the w values are powers of two.
#include "coregs3_course_program.hpp"

#include <bit>
#include <cstdio>

using namespace gt4::coregs3::course;

namespace {

int g_failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

Qword floats(float x, float y, float z, float w) {
  return {std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y), std::bit_cast<std::uint32_t>(z),
          std::bit_cast<std::uint32_t>(w)};
}

CourseConstants test_constants() {
  CourseConstants c;
  c.column = {floats(1, 0, 0, 0), floats(0, 1, 0, 0), floats(0, 0, 0, 1), floats(0, 0, 1, 0)};
  c.scale = floats(100, -50, 4096, 200);
  c.offset = floats(2048, 2048, 1000, 55);
  c.limit = floats(1e30f, 1e30f, 1e30f, 256);  // fog starts at w = 256
  c.guard = floats(0.5f, 0.5f, 1, 1);          // the guard band is twice the screen
  return c;
}

CourseVertexInput vertex(std::int32_t x, std::int32_t y, std::int32_t w, std::uint32_t red = 0) {
  return {{static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), static_cast<std::uint32_t>(w)},
          {4096u, static_cast<std::uint32_t>(-2048)},
          {red, 2, 3, 128}};
}

CourseStub track(CourseOutput output) { return {output, true, true, true}; }

CourseResult run(CourseOutput output, const std::vector<CourseVertexInput> &vertices, std::vector<std::uint32_t> strips) {
  CourseResult result;
  std::string error;
  check(run_course_program(test_constants(), track(output), vertices, strips, result, error), "the program runs");
  result.strip.resize(vertices.size());
  return result;
}

void test_stubs() {
  CourseStub stub;
  check(decode_course_stub(0x1CE8, stub) && stub.output == CourseOutput::two_sided && stub.loads_constants && stub.kicks_state && stub.dispatches_itop,
        "first dispatching stub");
  check(decode_course_stub(0x1D40, stub) && stub.output == CourseOutput::keep_positive && !stub.loads_constants && stub.kicks_state,
        "second entry keeps the constants");
  check(decode_course_stub(0x1D60, stub) && stub.output == CourseOutput::keep_positive && stub.loads_constants && !stub.kicks_state,
        "odd stub has no state packet");
  check(decode_course_stub(0x1EA8, stub) && stub.output == CourseOutput::clip_keep_negative && !stub.loads_constants,
        "last stub");
  check(decode_course_stub(0x1B88, stub) && stub.output == CourseOutput::keep_positive && !stub.loads_constants &&
            !stub.kicks_state && !stub.dispatches_itop,
        "a direct stub ignores the ITOP");
  for (const std::uint32_t entry : {0x1B00u, 0x1CE0u, 0x1CF8u, 0x1D44u, 0x1EC8u, 0x0080u})
    check(!decode_course_stub(entry, stub), "not a stub");
}

void test_vertex_lanes() {
  const CourseResult r = run(CourseOutput::two_sided, {vertex(64, 64, 256, 7), vertex(64, 64, 512), vertex(64, 64, 1024)}, {3});
  const CourseVertex &near = r.strip[0], &middle = r.strip[1], &far = r.strip[2];
  check(near.x() == (2048 + 25) * 16 && near.y() == 2035 * 16 + 8, "viewport: 0.25 * scale + offset in 12.4");
  check(near.z() == 1016 && middle.z() == 1008 && far.z() == 1004, "z: 1000 + 4096 / w");
  check(near.fog() == 255 && middle.fog() == 155 && far.fog() == 105, "fog: 55 + 200 * min(w, 256) / w");
  check(near.stq[0] == std::bit_cast<std::uint32_t>(1.0f / 256) && near.stq[1] == std::bit_cast<std::uint32_t>(-0.5f / 256) &&
            near.stq[2] == std::bit_cast<std::uint32_t>(1.0f / 256),
        "S, T, Q = u/w, v/w, 1/w with uv / 4096");
  check(near.rgba == Qword{7, 2, 3, 128}, "the colour is copied");
  check(near.adc() && middle.adc() && !far.adc(), "ADC on the first two vertices");
  check(near.cull == CourseCull::strip_start && far.cull == CourseCull::drawn, "reasons");
}

void test_float_rules() {
  const CourseResult r = run(CourseOutput::two_sided, {vertex(0, 0, 3), vertex(0, 0, 0), {{0, 0, 1}, {16777219, 0}, {}}}, {3});
  check(r.strip[0].stq[2] == 0x3EAAAAAAu, "1/3 is cut, not rounded");
  check(r.strip[1].stq[2] == 0x7F7FFFFFu, "1/0 is the largest value");
  check(r.strip[2].stq[0] == std::bit_cast<std::uint32_t>(16777218.0f / 4096.0f), "a large integer is cut");
}

void test_direct_input() {
  // Items of the direct stubs hold what 0x1810 would have produced.
  std::vector<CourseVertexInput> vertices{vertex(64, 64, 256), vertex(0, 64, 512), vertex(64, -3, 1024)};
  const CourseResult converted = run(CourseOutput::two_sided, vertices, {3});
  for (CourseVertexInput &v : vertices) convert_course_input(v);
  check(vertices[2].position[1] == std::bit_cast<std::uint32_t>(-3.0f) && vertices[0].uv[1] == std::bit_cast<std::uint32_t>(-0.5f),
        "conversion in place");
  CourseStub direct = track(CourseOutput::two_sided);
  direct.dispatches_itop = false;
  CourseResult result;
  std::string error;
  const std::vector<std::uint32_t> strips{3};
  check(run_course_program(test_constants(), direct, vertices, strips, result, error), "a direct item runs");
  for (std::size_t i = 0; i < result.strip.size(); ++i)
    check(result.strip[i].xyzf == converted.strip[i].xyzf && result.strip[i].stq == converted.strip[i].stq, "same output");
}

void test_facing() {
  const std::vector<CourseVertexInput> quad{vertex(0, 0, 256), vertex(64, 0, 256), vertex(0, 64, 256), vertex(64, 64, 256)};
  const std::vector<CourseVertexInput> back{quad[1], quad[0], quad[3], quad[2]};
  const std::vector<CourseVertexInput> flat{quad[0], quad[1], quad[1], quad[1]};
  struct Row {
    CourseOutput output;
    bool front, back, flat;  // drawn
  };
  for (const Row &row : {Row{CourseOutput::two_sided, true, true, true}, Row{CourseOutput::clip_two_sided, true, true, true},
                         Row{CourseOutput::keep_positive, true, false, false}, Row{CourseOutput::clip_keep_positive, true, false, false},
                         Row{CourseOutput::keep_negative, false, true, false}, Row{CourseOutput::clip_keep_negative, false, true, false}}) {
    for (const std::size_t k : {2u, 3u}) {
      check(run(row.output, quad, {4}).strip[k].adc() == !row.front, course_output_name(row.output));
      check(run(row.output, back, {4}).strip[k].adc() == !row.back, course_output_name(row.output));
      check(run(row.output, flat, {4}).strip[k].adc() == !row.flat, course_output_name(row.output));
    }
  }
  check(run(CourseOutput::clip_keep_negative, quad, {4}).strip[3].cull == CourseCull::facing, "the reason is facing");
}

void test_strips() {
  const CourseVertexInput a = vertex(0, 0, 256), b = vertex(64, 0, 256), c = vertex(0, 64, 256);
  for (const CourseOutput output : {CourseOutput::two_sided, CourseOutput::keep_positive, CourseOutput::clip_keep_positive}) {
    const CourseResult r = run(output, {a, b, c, a, b, c}, {3, 3});
    check(!r.strip[2].adc() && r.strip[3].adc() && r.strip[4].adc() && !r.strip[5].adc(), "a strip restarts ADC and parity");
  }
}

void test_frustum() {
  const std::vector<CourseVertexInput> beyond{vertex(300, 0, 256), vertex(300, 64, 256), vertex(400, 0, 256)};
  check(run(CourseOutput::clip_two_sided, beyond, {3}).strip[2].cull == CourseCull::outside, "all beyond one plane");
  check(!run(CourseOutput::two_sided, beyond, {3}).strip[2].adc(), "a loop without the clip test draws it");
  const std::vector<CourseVertexInput> guarded{vertex(0, 0, 256), vertex(400, 0, 256), vertex(0, 64, 256)};
  const CourseResult inside = run(CourseOutput::clip_two_sided, guarded, {3});
  check(!inside.strip[2].adc() && inside.polygons.empty(), "off the screen but inside the guard band");
}

void test_clipper() {
  // x' = 0.5 * 1024 = 512 is beyond w = 256: the two edges to the second vertex are cut at x = 512.
  const std::vector<CourseVertexInput> wide{vertex(0, 0, 256, 0), vertex(1024, 0, 256, 200), vertex(0, 64, 256, 0)};
  for (const CourseOutput output : {CourseOutput::clip_two_sided, CourseOutput::clip_keep_positive}) {
    const CourseResult r = run(output, wide, {3});
    check(r.strip[2].adc() && r.strip[2].cull == CourseCull::clipped && r.strip[2].fog() == 255, "the strip's own triangle is off");
    check(r.polygons.size() == 1 && r.polygons[0].size() == 4, "one polygon of four vertices");
    if (r.polygons.size() != 1 || r.polygons[0].size() != 4) continue;
    const std::vector<CourseVertex> &p = r.polygons[0];
    check(p[0].x() == 2048 * 16 && p[1].x() == 2048 * 16 && p[2].x() == 2248 * 16 && p[3].x() == 2248 * 16, "first, last, second, third");
    check(p[0].y() == 2048 * 16 && p[1].y() == 2035 * 16 + 8 && p[2].y() == 2048 * 16 && p[3].y() == 2041 * 16 + 12, "cut y");
    check(p[2].rgba[0] == 100 && p[3].rgba[0] == 100 && p[2].rgba[3] == 128, "blended colour");
    check(p[0].adc() && !p[1].adc() && !p[2].adc() && !p[3].adc(), "only the first polygon vertex carries ADC");
  }
  const CourseResult away = run(CourseOutput::clip_keep_negative, wide, {3});
  check(away.strip[2].adc() && away.polygons.empty(), "a triangle facing away is not clipped");

  // The same question at an odd strip vertex.
  const std::vector<CourseVertexInput> odd{vertex(0, 0, 256), vertex(64, 0, 256), vertex(0, 64, 256), vertex(1024, 64, 256)};
  check(run(CourseOutput::clip_keep_positive, odd, {4}).polygons.size() == 1, "odd vertex, kept side");
  check(run(CourseOutput::clip_keep_negative, odd, {4}).polygons.empty(), "odd vertex, other side");

  // One vertex behind the eye: CLIP compares with |w|, so x = 600 is beyond |-257|, and so is half of it.
  const std::vector<CourseVertexInput> behind{vertex(0, 0, 255), vertex(0, 64, 255), vertex(600, 0, -257)};
  const CourseResult r = run(CourseOutput::clip_two_sided, behind, {3});
  check(r.strip[2].adc() && r.strip[2].cull == CourseCull::clipped, "a vertex behind the eye sends the triangle to the clipper");
}

void test_refusals() {
  CourseResult result;
  std::string error;
  const std::vector<CourseVertexInput> three(3);
  const std::vector<std::uint32_t> shorter{2}, longer{4};
  check(!run_course_program(test_constants(), track(CourseOutput::two_sided), three, shorter, result, error), "a strip of two");
  check(!run_course_program(test_constants(), track(CourseOutput::two_sided), three, longer, result, error), "strips beyond the vertices");
}

}  // namespace

int main() {
  test_stubs();
  test_vertex_lanes();
  test_float_rules();
  test_direct_input();
  test_facing();
  test_strips();
  test_frustum();
  test_clipper();
  test_refusals();
  std::printf(g_failures == 0 ? "coregs3_course_program: all checks passed\n" : "coregs3_course_program: %d failures\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
