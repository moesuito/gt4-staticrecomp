#define _CRT_SECURE_NO_WARNINGS  // getenv
#include "coregs3_vu1_census.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <map>
#include <utility>
#include <vector>

namespace gt4::coregs3::course {
namespace {

struct Window {
  std::uint64_t first = 0, last = 0;
  bool requested = false;
};
const Window &window() {
  static const Window parsed = [] {
    Window w;
    const char *text = std::getenv("GT4_VU1_CENSUS");
    unsigned long long first = 0, last = 0;
    if (text == nullptr) return w;
    if (std::sscanf(text, "%llu-%llu", &first, &last) != 2 || last < first) {
      std::fprintf(stderr, "[census] GT4_VU1_CENSUS takes <first VBlank>-<last VBlank>: off\n");
      return w;
    }
    w.first = first, w.last = last, w.requested = true;
    return w;
  }();
  return parsed;
}

struct Row {
  std::uint64_t items = 0, vertices = 0, program_ns = 0, loop_ns = 0;
  std::uint64_t old_positions = 0, old_uv = 0, old_colours = 0, reads_lit = 0, reads_lit_vertices = 0;
  std::array<std::uint64_t, 6> outputs{};
  std::array<std::uint64_t, kCourseRefusalCount> refused_vertices{};
  std::map<std::uint32_t, std::uint64_t> prims;
};
std::atomic<std::uint64_t> g_vblank{0};
std::map<std::uint32_t, Row> g_rows;  // worker thread, read after it stopped

double share(std::uint64_t part, std::uint64_t whole) {
  return whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
}

}  // namespace

bool census_requested() { return window().requested; }
void census_vblank() noexcept { g_vblank.fetch_add(1, std::memory_order_relaxed); }
bool census_counting() noexcept {
  const std::uint64_t now = g_vblank.load(std::memory_order_relaxed);
  return now >= window().first && now <= window().last;
}

void census_note(const CensusItem &item) {
  Row &row = g_rows[item.program];
  ++row.items;
  row.vertices += item.vertices;
  row.program_ns += item.program_ns;
  row.loop_ns += item.loop_ns;
  row.old_positions += item.old_positions ? 1 : 0;
  row.old_uv += item.old_uv ? 1 : 0;
  row.old_colours += item.old_colours ? 1 : 0;
  row.reads_lit += item.reads_lit ? 1 : 0;
  row.reads_lit_vertices += item.reads_lit ? item.vertices : 0;
  ++row.outputs[static_cast<std::size_t>(item.output)];
  row.refused_vertices[static_cast<std::size_t>(item.refusal)] += item.vertices;
  ++row.prims[item.prim];
}

void print_census(std::FILE *out) {
  if (!census_requested()) return;
  const double vblanks = static_cast<double>(window().last - window().first + 1);
  std::vector<std::pair<std::uint32_t, const Row *>> order;
  std::uint64_t items = 0, vertices = 0, ns = 0;
  for (const auto &[program, row] : g_rows) {
    order.emplace_back(program, &row);
    items += row.items, vertices += row.vertices, ns += row.program_ns + row.loop_ns;
  }
  std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) {
    return a.second->program_ns + a.second->loop_ns > b.second->program_ns + b.second->loop_ns;
  });
  std::fprintf(out, "[census] VBlanks %llu-%llu; per VBlank: items %.1f vertices %.0f VU1 %.3f ms\n",
               static_cast<unsigned long long>(window().first), static_cast<unsigned long long>(window().last),
               static_cast<double>(items) / vblanks, static_cast<double>(vertices) / vblanks, static_cast<double>(ns) / 1.0e6 / vblanks);
  std::fprintf(out, "[census] program items/vb vertices/vb  vertices%%  time%%  program ms/vb  loop ms/vb  could go%%  old pos/uv/colour%%  reads lit items/vb vertices/vb\n");
  for (const auto &[program, row] : order) {
    std::fprintf(out, "[census]    %04X %8.2f %11.1f %9.2f %6.2f %14.4f %11.4f %10.2f  %.0f/%.0f/%.0f  %.2f %.0f  loops", program,
                 static_cast<double>(row->items) / vblanks, static_cast<double>(row->vertices) / vblanks, share(row->vertices, vertices),
                 share(row->program_ns + row->loop_ns, ns), static_cast<double>(row->program_ns) / 1.0e6 / vblanks,
                 static_cast<double>(row->loop_ns) / 1.0e6 / vblanks, share(row->refused_vertices[0], row->vertices),
                 share(row->old_positions, row->items), share(row->old_uv, row->items), share(row->old_colours, row->items),
                 static_cast<double>(row->reads_lit) / vblanks, static_cast<double>(row->reads_lit_vertices) / vblanks);
    for (const std::uint64_t count : row->outputs) std::fprintf(out, " %.0f", share(count, row->items));
    std::fprintf(out, "  refused");
    for (std::size_t why = 1; why < kCourseRefusalCount; ++why)
      if (row->refused_vertices[why] != 0)
        std::fprintf(out, " %s %.2f%%,", course_refusal_name(static_cast<CourseRefusal>(why)), share(row->refused_vertices[why], row->vertices));
    std::fprintf(out, "  PRIM");
    for (const auto &[prim, count] : row->prims) std::fprintf(out, " %03X:%.0f%%", prim, share(count, row->items));
    std::fprintf(out, "\n");
  }
}

}  // namespace gt4::coregs3::course
