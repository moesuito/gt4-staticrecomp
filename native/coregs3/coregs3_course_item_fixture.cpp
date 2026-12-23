// native_coregs3_course_item: the reader of the course cutover's step 3 on made-up items in a VU1 memory image. No game data.
//
// What it must hold: a taken item gives the reference's vertices exactly, its box holds every drawn triangle, no item that
// reaches the clipper is taken, a refused item changes nothing, and the in-place conversion is the program's.
#include "coregs3_course_item.hpp"

#include <bit>
#include <cstdio>
#include <cstring>

namespace {

using namespace gt4::coregs3::course;

int g_failures = 0;
void check(bool ok, const char *what) {
  if (ok) return;
  if (++g_failures <= 20) std::printf("FAIL: %s\n", what);
}

using Memory = std::vector<std::uint8_t>;
void put(Memory &memory, std::uint32_t at, const Qword &q) { std::memcpy(memory.data() + (at & 1023u) * 16u, q.data(), 16); }
Qword get(const Memory &memory, std::uint32_t at) {
  Qword q;
  std::memcpy(q.data(), memory.data() + (at & 1023u) * 16u, 16);
  return q;
}

constexpr std::uint32_t kTop = 0x1B8;

void place(Memory &memory, const RandomCourseItem &item) {
  const std::uint32_t count = static_cast<std::uint32_t>(item.vertices.size());
  for (std::uint32_t v = 0; v < count; ++v) {
    const CourseVertexInput &vertex = item.vertices[v];
    put(memory, kTop + v, {vertex.position[0], vertex.position[1], vertex.position[2], 0x11110000u + v});
    put(memory, kTop + 0x40 + v, {vertex.uv[0], vertex.uv[1], 0x22220000u + v, 0});
    put(memory, kTop + 0x80 + v, vertex.colour);
  }
  for (std::uint32_t s = 0; s <= item.strips.size(); ++s) {
    Qword q = get(memory, kTop + 0x40 + s);
    q[3] = 0xABCD0000u | (s == 0 ? static_cast<std::uint32_t>(item.strips.size()) : 3 * (item.strips[s - 1] - 2));
    put(memory, kTop + 0x40 + s, q);
  }
  put(memory, kTop + 0xC0, {0x8000u | count, 0x301E4000u, 0x412u, 0});
  for (std::uint32_t i = 0; i < 4; ++i) put(memory, kTop + 0xC1 + i, item.constants.column[i]);
  put(memory, kTop + 0xC5, item.constants.scale);
  put(memory, kTop + 0xC6, item.constants.offset);
  put(memory, kTop + 0xC7, item.constants.limit);
  put(memory, kTop + 0xC8, item.constants.guard);
}

void test_random_items() {
  std::mt19937 random(903);
  std::array<std::uint64_t, kCourseRefusalCount> seen{};
  std::uint64_t clipped = 0, nothing = 0, large_integers = 0;
  for (std::uint32_t n = 0; n < 60000; ++n) {
    RandomCourseItem item = random_course_item(n, random);
    if (item.vertices.size() < 3) continue;
    item.stub.loads_constants = n % 7 != 0;
    Memory memory(16384, 0x5A);
    place(memory, item);
    if (item.stub.dispatches_itop && n % 97 == 0) {  // beyond 24 bits the VU cuts
      Qword q = get(memory, kTop + 1);
      q[0] = 0x7FFFFFFFu, q[1] = 0x81234567u;
      put(memory, kTop + 1, q);
      item.vertices[1].position[0] = q[0], item.vertices[1].position[1] = q[1];
      ++large_integers;
    }
    const Memory before = memory;
    CourseItemRead read;
    const CourseRefusal refusal = read_course_item(memory.data(), kTop, item.stub, item.constants, read);
    seen[static_cast<std::size_t>(refusal)] += 1;
    check(memory == before, "the reader changes nothing");
    CourseResult expected;
    std::string error;
    check(run_course_program(item.constants, item.stub, item.vertices, item.strips, expected, error), "the reference runs");
    std::uint64_t to_clipper = 0;
    for (const CourseVertex &vertex : expected.strip) to_clipper += vertex.cull == CourseCull::clipped ? 1 : 0;
    clipped += to_clipper != 0 ? 1 : 0;
    if (refusal != CourseRefusal::none) continue;
    check(to_clipper == 0, "no item that reaches the clipper is taken");
    CourseResult result;
    check(run_course_record(read.record, read.payload(), result, error), "the record runs");
    check(result.strip.size() == expected.strip.size() && result.polygons.empty(), "the record holds the same strip");
    bool equal = true, held = true, drew = false;
    for (std::size_t v = 0; v < expected.strip.size() && equal; ++v) {
      const CourseVertex &a = expected.strip[v], &b = result.strip[v];
      equal = a.stq == b.stq && a.xyzf == b.xyzf && a.cull == b.cull;
      for (std::size_t lane = 0; lane < 4; ++lane) equal = equal && (a.rgba[lane] & 0xFFu) == b.rgba[lane];
      if (v < 2 || a.adc()) continue;
      drew = true;
      for (std::size_t corner = v - 2; corner <= v; ++corner) {
        const std::int32_t x = static_cast<std::int32_t>(expected.strip[corner].xyzf[0]), y = static_cast<std::int32_t>(expected.strip[corner].xyzf[1]);
        held = held && x >= read.record.box[0] && x <= read.record.box[2] && y >= read.record.box[1] && y <= read.record.box[3];
      }
    }
    check(equal, "the record gives the program's vertices");
    if (read.record.draws_nothing != 0) {
      ++nothing;
      check(!drew, "an item said to draw nothing draws nothing");
    } else {
      check(held, "the box holds every drawn triangle");
    }
    convert_item_in_place(memory.data(), kTop, read);
    for (std::uint32_t v = 0; v < item.vertices.size(); ++v) {
      CourseVertexInput vertex = item.vertices[v];
      if (item.stub.dispatches_itop) convert_course_input(vertex);
      const Qword p = get(memory, kTop + v), uv = get(memory, kTop + 0x40 + v), old = get(before, kTop + 0x40 + v);
      check(p[0] == vertex.position[0] && p[1] == vertex.position[1] && p[2] == vertex.position[2] && p[3] == 0x11110000u + v,
            "positions converted in place, lane w kept");
      check(uv[0] == vertex.uv[0] && uv[1] == vertex.uv[1] && uv[2] == old[2] && uv[3] == old[3], "UVs converted in place, the strip table kept");
    }
    // Two different depths among the drawn triangles, as the scan sees them.
    GpuCourseItem packed;
    packed.vertex_count = read.record.vertex_count;
    packed.program = read.record.output | 8u;
    packed.strip_start = read.record.strip_start;
    CourseWindow window;
    window.offset_x = 1728 * 16, window.offset_y = 1824 * 16, window.x1 = 639, window.y1 = 447, window.cull_uncovered = n % 2 == 0;
    CourseDepths depths, wanted;
    scan_course_depths(read.record.constants, packed, read.vertices.data(), window, depths);
    for (std::size_t v = 2; v < expected.strip.size(); ++v) {
      const CourseVertex *corner = &expected.strip[v - 2];
      if (corner[2].adc()) continue;
      const std::uint32_t x[3] = {corner[0].x(), corner[1].x(), corner[2].x()}, y[3] = {corner[0].y(), corner[1].y(), corner[2].y()};
      CourseRect rect;
      if (!front_end_draws(window, x, y, rect)) continue;
      if (!wanted.any) wanted.first = corner[0].z();
      wanted.any = true;
      for (int k = 0; k < 3; ++k) wanted.varies = wanted.varies || corner[k].z() != wanted.first;
    }
    check(depths.any == wanted.any && depths.varies == wanted.varies && (!wanted.any || depths.first == wanted.first), "the depth scan");
  }
  std::printf("taken %llu, draws nothing %llu, clipper %llu (items that clip %llu), eye plane %llu, window %llu, numbers %llu\n",
              static_cast<unsigned long long>(seen[0]), static_cast<unsigned long long>(nothing),
              static_cast<unsigned long long>(seen[static_cast<std::size_t>(CourseRefusal::clipper)]), static_cast<unsigned long long>(clipped),
              static_cast<unsigned long long>(seen[static_cast<std::size_t>(CourseRefusal::behind_eye)]),
              static_cast<unsigned long long>(seen[static_cast<std::size_t>(CourseRefusal::window)]),
              static_cast<unsigned long long>(seen[static_cast<std::size_t>(CourseRefusal::numbers)]));
  check(seen[0] > 1000 && clipped > 1000 && nothing != 0 && large_integers != 0, "the made-up items hold every case");
  for (const CourseRefusal wanted : {CourseRefusal::clipper, CourseRefusal::behind_eye, CourseRefusal::window, CourseRefusal::numbers})
    check(seen[static_cast<std::size_t>(wanted)] != 0, course_refusal_name(wanted));
}

// The lit reader against the item program run on the memory itself and the output loop on what it leaves.
void test_lit_items() {
  std::mt19937 random(909);
  std::array<std::uint64_t, kItemLightingCount> taken{};
  std::array<std::uint64_t, kCourseRefusalCount> seen{};
  for (std::uint32_t n = 0; n < 40000; ++n) {
    Memory memory(16384);
    const RandomLitItem item = place_random_lit_item(n, random, memory.data());
    const Memory before = memory;
    CourseItemRead lit, unlit;
    const CourseRefusal refusal = read_lit_item(memory.data(), item.top, item.stub, {}, item.program, lit);
    check(memory == before, "the lit reader changes nothing");
    seen[static_cast<std::size_t>(refusal)] += 1;
    if (refusal != CourseRefusal::none) continue;
    taken[static_cast<std::size_t>(item.program.lighting)] += 1;
    run_item_program(item.program, memory.data(), item.top);
    CourseStub converted = item.stub;
    converted.dispatches_itop = false;
    check(read_course_item(memory.data(), item.top, converted, {}, unlit) == CourseRefusal::none, "the same item after its program is taken too");
    check(unlit.record.box == lit.record.box && unlit.record.draws_nothing == lit.record.draws_nothing, "the same box");
    CourseResult wanted, got;
    std::string error;
    check(run_course_record(unlit.record, unlit.payload(), wanted, error) && run_course_record(lit.record, lit.payload(), got, error), "both records run");
    bool equal = wanted.strip.size() == got.strip.size();
    for (std::size_t v = 0; v < wanted.strip.size() && equal; ++v) {
      const CourseVertex &a = wanted.strip[v], &b = got.strip[v];
      equal = a.stq == b.stq && a.xyzf == b.xyzf && a.cull == b.cull;
      for (std::size_t c = 0; c < 4; ++c) equal = equal && (a.rgba[c] & 0xFFu) == (b.rgba[c] & 0xFFu);
    }
    check(equal, "the lit record gives the vertices of the program");
    // Through a batch and back.
    GpuCourseBatch batch;
    append_course_record(batch, unlit.record, unlit.payload(), {});
    append_course_record(batch, lit.record, lit.payload(), {});
    append_course_record(batch, lit.record, lit.payload(), {});
    check(batch.items[1].light == batch.items[2].light && batch.items[0].constants == batch.items[2].constants, "a repeated block is kept once");
    CourseResult again;
    check(run_course_record(record_of(batch, batch.items[2]), payload_of(batch, batch.items[2]), again, error) && again.strip.size() == got.strip.size(), "the batch holds the record");
    for (std::size_t v = 0; v < got.strip.size() && v < again.strip.size(); ++v)
      check(again.strip[v].stq == got.strip[v].stq && again.strip[v].rgba == got.strip[v].rgba && again.strip[v].xyzf == got.strip[v].xyzf, "a vertex of the batch's record");
  }
  std::printf("lit items: taken");
  for (std::size_t i = 0; i < taken.size(); ++i) {
    if (!lights_on_graphics_card(static_cast<ItemLighting>(i))) continue;
    std::printf(" %s %llu,", item_lighting_name(static_cast<ItemLighting>(i)), static_cast<unsigned long long>(taken[i]));
    check(taken[i] > 100, "items of every routine are taken");
  }
  std::printf(" refused for their numbers %llu\n", static_cast<unsigned long long>(seen[static_cast<std::size_t>(CourseRefusal::numbers)]));
}

void test_refusals() {
  std::mt19937 random(1);
  RandomCourseItem item;
  CourseItemRead read;
  Memory memory;
  std::uint32_t n = 0;
  do {  // an item the reader takes
    item = random_course_item(n++, random);
    item.stub.loads_constants = true;
    memory.assign(16384, 0);
    place(memory, item);
  } while (read_course_item(memory.data(), kTop, item.stub, item.constants, read) != CourseRefusal::none || item.strips.size() < 2);
  const auto with = [&](std::uint32_t at, const Qword &q) {
    Memory changed = memory;
    put(changed, at, q);
    return read_course_item(changed.data(), kTop, item.stub, item.constants, read);
  };
  const Qword tag = get(memory, kTop + 0xC0), table = get(memory, kTop + 0x40), first = get(memory, kTop + 0x41);
  check(with(kTop + 0xC0, {tag[0] & 0x7FFFu, tag[1], tag[2], 0}) == CourseRefusal::tag, "no EOP");
  check(with(kTop + 0xC0, {tag[0], tag[1] & ~0x4000u, tag[2], 0}) == CourseRefusal::tag, "no PRE");
  check(with(kTop + 0xC0, {tag[0], tag[1] & ~(8u << 15), tag[2], 0}) == CourseRefusal::tag, "flat shading");
  check(with(kTop + 0xC0, {tag[0], tag[1] ^ (1u << 15), tag[2], 0}) == CourseRefusal::tag, "a fan");
  check(with(kTop + 0xC0, {tag[0], tag[1] | 0x100u << 15, tag[2], 0}) == CourseRefusal::tag, "UV addressing");
  check(with(kTop + 0xC0, {tag[0], tag[1], 0x512u, 0}) == CourseRefusal::tag, "other registers");
  check(with(kTop + 0xC0, {0x8000u | 65u, tag[1], tag[2], 0}) == CourseRefusal::tag, "too many vertices");
  check(with(kTop + 0x40, {table[0], table[1], table[2], 0}) == CourseRefusal::strips, "no strips");
  check(with(kTop + 0x40, {table[0], table[1], table[2], table[3] + 1}) == CourseRefusal::strips, "a strip too many");
  check(with(kTop + 0x41, {first[0], first[1], first[2], first[3] + 1}) == CourseRefusal::strips, "not a multiple of three");
  Qword column = get(memory, kTop + 0xC1);
  column[2] = 0x7F800000u;
  check(with(kTop + 0xC1, column) == CourseRefusal::numbers, "an infinite matrix");
  Qword scale = get(memory, kTop + 0xC5);
  scale[2] = 0x80000000u;
  check(with(kTop + 0xC5, scale) == CourseRefusal::one_depth, "a textured item without a depth scale");
  Memory flat = memory;  // the sky: every z the same, and z and w of clip space from the translation alone
  for (std::uint32_t axis = 0; axis < 3; ++axis) {
    Qword q = get(flat, kTop + 0xC1 + axis);
    q[2] = axis == 2 ? 0xBF800000u : 0u, q[3] = axis == 0 ? 0x80000000u : 0u;
    put(flat, kTop + 0xC1 + axis, q);
  }
  put(flat, kTop + 0xC4, {0, 0, 0, 0x3F800000u});
  const auto taken_as = [&] { return read_course_item(flat.data(), kTop, item.stub, item.constants, read); };
  check(taken_as() != CourseRefusal::one_depth, "a flat matrix with vertices at different z");
  for (std::uint32_t v = 0; v < item.vertices.size(); ++v) {
    Qword q = get(flat, kTop + v);
    q[2] = get(flat, kTop)[2];
    put(flat, kTop + v, q);
  }
  check(taken_as() == CourseRefusal::one_depth, "the same with one z");
  Memory plain = memory;
  put(plain, kTop + 0xC5, scale);
  put(plain, kTop + 0xC0, {tag[0], tag[1] & ~(0x10u << 15), tag[2], 0});
  check(read_course_item(plain.data(), kTop, item.stub, item.constants, read) == CourseRefusal::none, "the same without a texture is taken");
}

}  // namespace

int main() {
  test_random_items();
  test_lit_items();
  test_refusals();
  std::printf(g_failures == 0 ? "native_coregs3_course_item: all checks passed\n" : "native_coregs3_course_item: %d failures\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
