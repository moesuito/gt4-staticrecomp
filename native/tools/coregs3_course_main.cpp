// TASK-090 CoreGS 3.0: the CPU reference of the track program (coregs3_course_program.hpp) against what VU1 emitted.
//
//   gt4_coregs3_course compare <tap.gt4tap> <capture.gt4scene> [--list <n>]
//
// For every captured item that runs ITOP 0x0080 the tool rebuilds the VU1 inputs from the capture alone (the item's VIF
// packet, the draw's matrix upload and the MSCAL stub), runs the reference and compares every emitted vertex with the
// GIF packet of the same item in the tap, without any tolerance. Items are tied to GIF packets by the guest address of
// their VIF packet and by the GIF tag, never by the vertex values. Exit code 1 when anything differs or is not compared.
#define _CRT_SECURE_NO_WARNINGS
#include "coregs3_course_program.hpp"
#include "coregs3_scene.hpp"
#include "coregs3_tap.hpp"
#include "coregs3_tap_file.hpp"
#include "coregs3_vif.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

using namespace gt4::coregs3;
using course::CourseConstants;
using course::CourseOutput;
using course::CourseVertex;
using course::Qword;

constexpr std::uint32_t kTrackProgram = 0x0080u;
constexpr std::uint32_t kPositionQword = 0x00u, kUvQword = 0x40u, kColourQword = 0x80u, kTagQword = 0xC0u;

bool read_file(const char *path, std::vector<std::uint8_t> &data) {
  std::FILE *file = std::fopen(path, "rb");
  if (file == nullptr) return false;
  std::fseek(file, 0, SEEK_END);
  const long size = std::ftell(file);
  std::fseek(file, 0, SEEK_SET);
  data.resize(size > 0 ? static_cast<std::size_t>(size) : 0u);
  const bool ok = data.empty() || std::fread(data.data(), 1, data.size(), file) == data.size();
  std::fclose(file);
  return ok;
}

bool load_scene(const char *path, std::vector<FrameSnapshot> &frames, std::string &error) {
  std::vector<std::uint8_t> data;
  SceneHeader header;
  if (!read_file(path, data)) {
    error = std::string("cannot read ") + path;
    return false;
  }
  if (!parse_scene_header(data.data(), data.size(), header, error)) return false;
  for (std::size_t at = 16; at < data.size();) {
    FrameSnapshot frame;
    const std::size_t consumed = parse_frame_block(data.data() + at, data.size() - at, header.version, frame, error);
    if (consumed == 0) return false;
    at += consumed;
    frames.push_back(std::move(frame));
  }
  return true;
}

// The half of the VU1 data memory an item fills, with a record of which lanes were ever written.
struct ItemMemory {
  std::array<Qword, kVuQwords> lane{};
  std::array<std::uint8_t, kVuQwords> written{};
};

// Applies an item's UNPACKs over what the buffer already holds. Only the lanes the VIF really writes change.
bool unpack_item(const FrameSnapshot &frame, const CapturedItem &item, ItemMemory &memory, ItemMemory &own) {
  own = {};
  if (item.packet_bytes == 0) return false;
  const VifPacket packet = decode_packet(frame.packets.data() + item.packet_offset, item.packet_bytes);
  if (!packet.ok || packet.cycle_cl != 1 || packet.cycle_wl != 1) return false;
  for (const VifCommand &command : packet.commands) {
    if (!command.unpack || !command.tops) continue;
    for (std::uint32_t n = 0; n < command.vectors; ++n) {
      const std::uint32_t at = (command.destination + n) % kVuQwords, row = std::min(n, 3u);
      for (std::uint32_t lane = 0; lane < 4; ++lane)
        if (!command.masked || ((command.stmask >> ((row * 4 + lane) * 2)) & 3u) != 3u) own.written[at] |= 1u << lane;
    }
  }
  for (std::uint32_t at = 0; at < kVuQwords; ++at)
    for (std::uint32_t lane = 0; lane < 4; ++lane)
      if ((own.written[at] >> lane) & 1u) {
        std::memcpy(&own.lane[at][lane], packet.packed.data() + at * 16u + lane * 4u, 4);
        memory.lane[at][lane] = own.lane[at][lane];
        memory.written[at] |= 1u << lane;
      }
  return true;
}

// The programs that start with 0x1810 or 0x1878 leave the item memory converted: positions and UVs become floats where
// they lie. It matters to a later item without a UV channel, which reads what the last item in this buffer left there.
// The car body's program keeps its normals at 0x40 and is not modelled: an untextured item after it gets other S and T
// here than in the tap, which the report names.
void convert_in_place(const CapturedItem &item, ItemMemory &memory) {
  course::CourseStub stub;
  if (item.run_valid == 0 || !course::decode_course_stub((item.run_mscal & 0xFFFFu) * 8u, stub) || !stub.dispatches_itop) return;
  const std::uint32_t program = (item.run_itop & 0x3FFu) * 8u;
  bool converts = false;
  for (const std::uint32_t known : {0x0080u, 0x14D8u, 0x0250u, 0x03D8u, 0x0B08u, 0x0C68u}) converts = converts || program == known;
  if (!converts) return;
  const std::uint32_t count = std::min(memory.lane[kTagQword][0] & 0x7FFFu, 64u);
  for (std::uint32_t v = 0; v < count; ++v) {
    Qword &position = memory.lane[kPositionQword + v], &uv = memory.lane[kUvQword + v];
    course::CourseVertexInput vertex{{position[0], position[1], position[2]}, {uv[0], uv[1]}, {}};
    course::convert_course_input(vertex);
    std::copy(vertex.position.begin(), vertex.position.end(), position.begin());
    std::copy(vertex.uv.begin(), vertex.uv.end(), uv.begin());
  }
}

// ---- The constants (TOP+0xC1..0xC8) of a draw ----------------------------------------------------------------------

struct ConstantStats {
  std::uint64_t from_packet = 0, from_vu0 = 0, neither = 0, without_viewport = 0, camera_block_differs = 0;
  std::uint64_t rounded = 0, cut = 0;  // VU0 columns times the shape's value: which rounding gives the packet
};

float value_of(std::uint32_t bits) { return std::bit_cast<float>(bits); }

// The product cut toward zero, as the EE's own arithmetic does it. The double product of two floats is exact.
std::uint32_t cut_product(float a, float b) {
  const double exact = static_cast<double>(a) * static_cast<double>(b);
  float result = static_cast<float>(exact);
  if (std::fabs(static_cast<double>(result)) > std::fabs(exact)) result = std::nextafterf(result, 0.0f);
  return std::bit_cast<std::uint32_t>(result);
}

// The upload of func_0049E548 (docs/COREGS3-HOOKS.md 10.2, 21.3): the columns from the read-back packet when it still
// holds this draw's upload, else VU0 vf24..vf27 times the shape's value. The viewport rows only exist in the packet;
// the eighth qword (the guard band) is not in the packet copy and comes from the PGL block the camera hook saved.
bool draw_constants(const FrameSnapshot &frame, const CapturedDraw &draw, CourseConstants &constants, bool &viewport,
                    ConstantStats &stats) {
  const bool packet = draw.matrix_packet_valid != 0 && draw.matrix_packet[0][3] == 0x6C08C0C1u;
  const float value = value_of(draw.cmd_value);
  std::array<Qword, 4> vu0{}, rounded{};
  for (std::size_t column = 0; column < 4; ++column)
    for (std::size_t lane = 0; lane < 4; ++lane) {
      const std::uint32_t bits = draw.vf[column][lane];
      const bool scaled = column < 3 && value != 0.0f;
      vu0[column][lane] = scaled ? cut_product(value_of(bits), value) : bits;
      rounded[column][lane] = scaled ? std::bit_cast<std::uint32_t>(value_of(bits) * value) : bits;
    }
  if (packet) {
    for (std::size_t lane = 0; lane < 4; ++lane) {
      for (std::size_t column = 0; column < 4; ++column) constants.column[column][lane] = draw.matrix_packet[1 + column][lane];
      constants.scale[lane] = draw.matrix_packet[5][lane];
      constants.offset[lane] = draw.matrix_packet[6][lane];
      constants.limit[lane] = draw.matrix_packet[7][lane];
    }
    viewport = true;
    stats.from_packet += 1;
    if (constants.column == vu0) stats.cut += 1;
    if (constants.column == rounded) stats.rounded += 1;
    if (constants.column != vu0 && constants.column != rounded) stats.neither += 1;
    // The guard band comes from the camera hook's copy of the same block, so its other three rows must agree.
    if (std::memcmp(frame.camera.pgl_block_k4, draw.matrix_packet[5], 48) != 0) stats.camera_block_differs += 1;
  } else {
    constants.column = vu0;
    stats.from_vu0 += 1;
    if (!viewport) stats.without_viewport += 1;
  }
  for (std::size_t lane = 0; lane < 4; ++lane) constants.guard[lane] = frame.camera.pgl_block_k4[12 + lane];
  return viewport;
}

// ---- The tap: which GIF packets belong to which item ---------------------------------------------------------------

struct ItemRef {
  std::size_t frame = 0, draw = 0, item = 0;
};

struct Job {
  std::vector<ItemRef> items;
  std::vector<const TapFileRecord *> kicks;
};

// Walks the posted VIF packets in order and gives each captured item its job. A frame starts where its first items
// appear one after the other; from there both lists are in the same order.
std::map<std::uint64_t, Job> tie_jobs(const std::vector<FrameSnapshot> &frames,
                                      const std::vector<TapFileRecord> &records, std::uint64_t &untied) {
  std::map<std::uint64_t, Job> jobs;
  std::vector<const TapFileRecord *> sources;
  for (const TapFileRecord &record : records) {
    if (record.kind == kTapKindSource) sources.push_back(&record);
    if (record.kind == kTapKindGif) jobs[record.job].kicks.push_back(&record);
  }
  std::size_t from = 0;
  for (std::size_t f = 0; f < frames.size(); ++f) {
    std::vector<ItemRef> items;
    std::vector<std::uint32_t> address;
    for (std::size_t d = 0; d < frames[f].draws.size(); ++d)
      for (std::size_t i = 0; i < frames[f].draws[d].item_count; ++i) {
        items.push_back({f, d, i});
        address.push_back(frames[f].draws[d].items[i].address);
      }
    constexpr std::size_t kAnchor = 24, kLookAhead = 256;
    std::size_t start = sources.size();
    for (std::size_t s = from; s < sources.size() && items.size() >= kAnchor; ++s) {
      if (sources[s]->address != address[0]) continue;
      std::size_t matched = 0;
      for (std::size_t at = s; at < std::min(sources.size(), s + 4 * kAnchor) && matched < kAnchor; ++at)
        if (sources[at]->address == address[matched]) ++matched;
      if (matched == kAnchor) {
        start = s;
        break;
      }
    }
    std::size_t next = 0;
    for (std::size_t s = start; s < sources.size() && next < items.size(); ++s)
      for (std::size_t at = next; at < std::min(items.size(), next + kLookAhead); ++at)
        if (address[at] == sources[s]->address) {
          jobs[sources[s]->job].items.push_back(items[at]);
          untied += at - next;
          next = at + 1;
          from = s + 1;
          break;
        }
    untied += items.size() - next;
  }
  return jobs;
}

// ---- Comparison ----------------------------------------------------------------------------------------------------

struct Fields {
  std::uint64_t vertices = 0, exact = 0;
  std::uint64_t x = 0, y = 0, z = 0, fog = 0, adc = 0, rgba = 0, s = 0, t = 0, q = 0;
  std::uint64_t raw = 0;  // every bit of the lanes the GS reads or ignores, but the unused w lane of STQ
};

Qword qword_at(const std::uint8_t *data, std::size_t index) {
  Qword value;
  std::memcpy(value.data(), data + index * 16u, 16);
  return value;
}

bool same_colour(const Qword &a, const Qword &b) {
  for (std::size_t lane = 0; lane < 4; ++lane)
    if ((a[lane] & 0xFFu) != (b[lane] & 0xFFu)) return false;
  return true;
}

// Returns the names of the fields that differ, empty when the vertex is equal.
std::string compare_vertex(const CourseVertex &expected, const CourseVertex &tapped, Fields &fields) {
  std::string different;
  const auto count = [&](bool equal, std::uint64_t &counter, const char *name) {
    if (equal) counter += 1;
    else different += different.empty() ? std::string(name) : std::string("+") + name;
  };
  fields.vertices += 1;
  count(expected.x() == tapped.x(), fields.x, "X");
  count(expected.y() == tapped.y(), fields.y, "Y");
  count(expected.z() == tapped.z(), fields.z, "Z");
  count(expected.fog() == tapped.fog(), fields.fog, "fog");
  count(expected.adc() == tapped.adc(), fields.adc, "ADC");
  count(same_colour(expected.rgba, tapped.rgba), fields.rgba, "RGBA");
  count(expected.stq[0] == tapped.stq[0], fields.s, "S");
  count(expected.stq[1] == tapped.stq[1], fields.t, "T");
  count(expected.stq[2] == tapped.stq[2], fields.q, "Q");
  if (different.empty()) fields.exact += 1;
  if (expected.xyzf == tapped.xyzf && expected.rgba == tapped.rgba && expected.stq[0] == tapped.stq[0] &&
      expected.stq[1] == tapped.stq[1] && expected.stq[2] == tapped.stq[2])
    fields.raw += 1;
  return different;
}

void print_fields(const char *name, const Fields &f) {
  std::printf("%-24s %8llu %8llu %8llu %8llu %8llu %8llu %8llu %8llu %8llu %8llu %8llu %8llu\n", name,
              static_cast<unsigned long long>(f.vertices), static_cast<unsigned long long>(f.exact),
              static_cast<unsigned long long>(f.x), static_cast<unsigned long long>(f.y),
              static_cast<unsigned long long>(f.z), static_cast<unsigned long long>(f.fog),
              static_cast<unsigned long long>(f.adc), static_cast<unsigned long long>(f.rgba),
              static_cast<unsigned long long>(f.s), static_cast<unsigned long long>(f.t),
              static_cast<unsigned long long>(f.q), static_cast<unsigned long long>(f.raw));
}

struct OutputCensus {
  std::uint64_t items = 0, vertices = 0, polygons = 0, polygon_vertices = 0;
  std::array<std::uint64_t, course::kCourseCullCount> cull{};
};

// What the screen would say about a drawn in-strip triangle: the sign rule of docs/COREGS3-HOOKS.md section 6.
struct ScreenFacing {
  std::uint64_t positive = 0, negative = 0, zero = 0;
};

int command_compare(const char *tap_path, const char *scene_path, int list_limit) {
  std::vector<std::uint8_t> tap;
  std::vector<TapFileRecord> records;
  std::vector<FrameSnapshot> frames;
  std::string error;
  if (!read_tap_file(tap_path, tap, records, error) || !load_scene(scene_path, frames, error)) {
    std::fprintf(stderr, "gt4_coregs3_course: %s\n", error.c_str());
    return 2;
  }
  std::uint64_t untied = 0;
  const std::map<std::uint64_t, Job> jobs = tie_jobs(frames, records, untied);
  std::map<std::array<std::size_t, 3>, std::pair<const Job *, std::size_t>> job_of;
  for (const auto &[id, job] : jobs)
    for (std::size_t i = 0; i < job.items.size(); ++i)
      job_of[{job.items[i].frame, job.items[i].draw, job.items[i].item}] = {&job, i};

  // Pass 1, in submission order: the inputs and the reference output of every item.
  struct Run {
    bool track = false, ran = false;
    std::string refusal;
    course::CourseStub stub;
    Qword tag{};
    course::CourseResult result;
  };
  std::map<std::array<std::size_t, 3>, Run> runs;
  std::map<std::string, ConstantStats> constant_stats;
  CourseConstants constants;
  bool viewport = false, loaded = false;
  ItemMemory memory[2], own;
  unsigned buffer = 0;
  std::uint64_t carried_channels = 0;
  for (std::size_t f = 0; f < frames.size(); ++f)
    for (std::size_t d = 0; d < frames[f].draws.size(); ++d) {
      const CapturedDraw &draw = frames[f].draws[d];
      for (std::size_t i = 0; i < draw.item_count; ++i) {
        const CapturedItem &item = draw.items[i];
        Run &run = runs[{f, d, i}];
        const bool unpacked = unpack_item(frames[f], item, memory[buffer], own);
        ItemMemory &input = memory[buffer];
        buffer ^= 1u;  // every MSCAL flips VIF1's double buffer
        const bool stub = item.run_valid != 0 && course::decode_course_stub((item.run_mscal & 0xFFFFu) * 8u, run.stub);
        if (stub && run.stub.loads_constants) loaded = draw_constants(frames[f], draw, constants, viewport, constant_stats[pass_name(draw.pass)]);
        run.track = item.run_valid != 0 && (item.run_itop & 0x3FFu) * 8u == kTrackProgram;
        run.tag = input.lane[kTagQword];
        if (!run.track) {
          convert_in_place(item, input);
          continue;
        }
        if (!stub) run.refusal = "unknown MSCAL stub";
        else if (!loaded) run.refusal = "no viewport constants seen yet";
        else if (!unpacked) run.refusal = "the VIF packet does not decode";
        if (!run.refusal.empty()) continue;
        const std::uint32_t count = run.tag[0] & 0x7FFFu;
        std::vector<course::CourseVertexInput> vertices(count);
        bool complete = count <= 64, carried = false;
        for (std::uint32_t v = 0; v < count && complete; ++v) {
          for (std::size_t lane = 0; lane < 3; ++lane)
            vertices[v].position[lane] = input.lane[kPositionQword + v][lane];
          for (std::size_t lane = 0; lane < 2; ++lane)
            vertices[v].uv[lane] = input.lane[kUvQword + v][lane];
          vertices[v].colour = input.lane[kColourQword + v];
          complete = (input.written[kPositionQword + v] & 7u) == 7u && (input.written[kUvQword + v] & 3u) == 3u &&
                     input.written[kColourQword + v] == 15u;
          carried = carried || (own.written[kPositionQword + v] & 7u) != 7u || (own.written[kUvQword + v] & 3u) != 3u ||
                    own.written[kColourQword + v] != 15u;
        }
        if (carried) carried_channels += 1;
        if (!complete) {
          run.refusal = "an input channel was never uploaded";
          continue;
        }
        std::vector<std::uint32_t> strips;
        const std::uint32_t strip_count = input.lane[kUvQword][3] & 0xFFFFu;
        for (std::uint32_t s = 0; s < strip_count && s < 63; ++s)
          strips.push_back((input.lane[kUvQword + 1 + s][3] & 0xFFFFu) / 3u + 2u);
        run.ran = course::run_course_program(constants, run.stub, vertices, strips, run.result, run.refusal);
        if (run.stub.dispatches_itop) convert_in_place(item, input);
      }
    }

  // Pass 2: the tap.
  Fields all, polygon_fields;
  std::map<std::string, Fields> by_pass, by_output;
  std::map<std::string, OutputCensus> census;
  std::map<std::string, ScreenFacing> facing;
  std::map<std::string, std::uint64_t> causes, not_compared;
  std::uint64_t direct_items = 0, items = 0, compared_items = 0, exact_items = 0, polygon_mismatch = 0, listed = 0;
  std::map<const Job *, std::size_t> cursor;
  const auto kick_tag = [&](const TapFileRecord &kick) { return qword_at(tap.data() + kick.offset, 0); };
  const auto tapped_vertex = [&](const TapFileRecord &kick, std::size_t v) {
    CourseVertex vertex;
    const std::uint8_t *data = tap.data() + kick.offset;
    vertex.stq = qword_at(data, 1 + 3 * v);
    vertex.rgba = qword_at(data, 2 + 3 * v);
    vertex.xyzf = qword_at(data, 3 + 3 * v);
    return vertex;
  };
  for (const auto &[id, run] : runs) {
    const CapturedDraw &draw = frames[id[0]].draws[id[1]];
    const auto tied = job_of.find(id);
    const TapFileRecord *strip = nullptr;
    std::size_t strip_at = 0, before = 0;
    if (tied != job_of.end()) {
      const Job &job = *tied->second.first;
      before = cursor[&job];
      const std::uint32_t count = run.tag[0] & 0x7FFFu;
      const auto matches = [&](std::size_t at) {
        return at < job.kicks.size() && job.kicks[at]->bytes == (1u + 3u * count) * 16u && kick_tag(*job.kicks[at]) == run.tag;
      };
      strip_at = before + (run.ran ? (run.stub.kicks_state ? 1u : 0u) + run.result.polygons.size() : 0u);
      if (!run.ran || !matches(strip_at))
        for (strip_at = before; strip_at < job.kicks.size() && !matches(strip_at); ++strip_at) {}
      if (strip_at < job.kicks.size()) {
        strip = job.kicks[strip_at];
        cursor[&job] = strip_at + 1;
      }
    }
    if (!run.track) continue;
    items += 1;
    if (!run.stub.dispatches_itop) direct_items += 1;
    if (!run.ran || strip == nullptr) {
      not_compared[!run.ran ? run.refusal : tied == job_of.end() ? "the VIF packet is not in the tap" : "no GIF packet with the item's tag"] += 1;
      continue;
    }
    compared_items += 1;
    const std::string pass = pass_name(draw.pass), output = course::course_output_name(run.stub.output);
    bool item_exact = true;
    // Bit 4 of the tag's PRIM field: without texturing the GS never looks at S, T and Q.
    const bool textured = ((run.tag[1] >> 19) & 1u) != 0;
    const auto note = [&](const std::string &different, const CourseVertex &expected, const CourseVertex &got, std::size_t v,
                          const char *kind) {
      if (different.empty()) return;
      item_exact = false;
      causes[std::string(kind) + " | " + pass + " | " + output + " | " + course::course_cull_name(expected.cull) + " | " + different +
             (textured ? "" : " | untextured")] += 1;
      if (listed++ < static_cast<std::uint64_t>(list_limit))
        std::printf("differs: frame %zu draw %zu item %zu %s vertex %zu (%s): %s  xyzf %08X %08X %08X %08X / %08X %08X %08X %08X\n",
                    id[0], id[1], id[2], kind, v, course::course_cull_name(expected.cull), different.c_str(), expected.xyzf[0],
                    expected.xyzf[1], expected.xyzf[2], expected.xyzf[3], got.xyzf[0], got.xyzf[1], got.xyzf[2], got.xyzf[3]);
    };
    OutputCensus &row = census[output];
    row.items += 1;
    for (std::size_t v = 0; v < run.result.strip.size(); ++v) {
      const CourseVertex &expected = run.result.strip[v];
      const CourseVertex got = tapped_vertex(*strip, v);
      compare_vertex(expected, got, by_pass[pass]);
      compare_vertex(expected, got, by_output[output]);
      note(compare_vertex(expected, got, all), expected, got, v, "strip");
      row.vertices += 1;
      row.cull[static_cast<std::size_t>(expected.cull)] += 1;
    }
    // The old sign test, on the tapped 12.4 positions of the triangles VU1 draws.
    for (std::size_t v = 2; v < run.result.strip.size(); ++v) {
      const CourseVertex a = tapped_vertex(*strip, v - 2), b = tapped_vertex(*strip, v - 1), c = tapped_vertex(*strip, v);
      if (c.adc()) continue;
      const auto delta = [](std::uint32_t to, std::uint32_t from) {
        return static_cast<std::int64_t>(static_cast<std::int16_t>(static_cast<std::uint16_t>(to - from)));
      };
      std::size_t in_strip = v;  // the parity counts from the strip's own start
      while (in_strip > 0 && !(run.result.strip[in_strip].cull == course::CourseCull::strip_start &&
                               run.result.strip[in_strip - 1].cull == course::CourseCull::strip_start))
        --in_strip;
      const std::size_t start = in_strip == 0 ? 0 : in_strip - 1;
      std::int64_t area = delta(b.x(), a.x()) * delta(c.y(), a.y()) - delta(c.x(), a.x()) * delta(b.y(), a.y());
      if ((v - start) % 2 != 0) area = -area;
      ScreenFacing &sides = facing[output];
      (area > 0 ? sides.positive : area < 0 ? sides.negative : sides.zero) += 1;
    }
    const std::size_t polygons = run.result.polygons.size(), lead = run.stub.kicks_state ? 1u : 0u;
    row.polygons += polygons;
    if (strip_at - before != lead + polygons) {
      polygon_mismatch += 1;
      item_exact = false;
      causes[std::string("polygon count | ") + output] += 1;
    } else {
      for (std::size_t p = 0; p < polygons; ++p) {
        const TapFileRecord &kick = *tied->second.first->kicks[before + lead + p];
        const std::vector<CourseVertex> &polygon = run.result.polygons[p];
        if (kick.bytes != (1u + 3u * polygon.size()) * 16u) {
          item_exact = false;
          causes[std::string("polygon size | ") + output] += 1;
          continue;
        }
        for (std::size_t v = 0; v < polygon.size(); ++v) {
          const CourseVertex got = tapped_vertex(kick, v);
          note(compare_vertex(polygon[v], got, polygon_fields), polygon[v], got, v, "polygon");
          row.polygon_vertices += 1;
        }
      }
    }
    if (item_exact) exact_items += 1;
  }

  std::printf("frames %zu (VBlanks %llu..%llu), items of all programs %zu, not tied to a posted packet %llu\n", frames.size(),
              frames.empty() ? 0ull : static_cast<unsigned long long>(frames.front().vblank),
              frames.empty() ? 0ull : static_cast<unsigned long long>(frames.back().vblank), runs.size(),
              static_cast<unsigned long long>(untied));
  std::printf("ITOP 0x0080: %llu items (%llu of them through a direct stub), %llu compared, %llu exact in every field, polygons included\n",
              static_cast<unsigned long long>(items), static_cast<unsigned long long>(direct_items), static_cast<unsigned long long>(compared_items),
              static_cast<unsigned long long>(exact_items));
  const auto number = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
  std::printf("items reading a channel an earlier item left: %llu\n", number(carried_channels));
  std::printf("\n%-24s %8s %8s %8s %8s %8s %8s %8s\n", "constant uploads", "packet", "VU0", "=VU0 cut", "=rounded",
              "=neither", "no view", "view!=K4");
  for (const auto &[name, c] : constant_stats)
    std::printf("%-24s %8llu %8llu %8llu %8llu %8llu %8llu %8llu\n", name.c_str(), number(c.from_packet), number(c.from_vu0),
                number(c.cut), number(c.rounded), number(c.neither), number(c.without_viewport), number(c.camera_block_differs));
  for (const auto &[reason, count] : not_compared)
    std::printf("not compared: %llu items, %s\n", static_cast<unsigned long long>(count), reason.c_str());
  std::printf("\n%-24s %8s %8s %8s %8s %8s %8s %8s %8s %8s %8s %8s %8s\n", "equal to the tap", "vertices", "all", "X", "Y", "Z",
              "fog", "ADC", "RGBA", "S", "T", "Q", "raw bits");
  print_fields("strip vertices", all);
  print_fields("clipper vertices", polygon_fields);
  for (const auto &[name, fields] : by_pass) print_fields(("pass " + name).c_str(), fields);
  for (const auto &[name, fields] : by_output) print_fields(name.c_str(), fields);
  std::printf("\n%-24s %8s %8s %8s %8s %8s %8s %8s %8s %8s\n", "why (reference)", "items", "vertices", "drawn", "start",
              "outside", "clipped", "facing", "polygons", "poly.vtx");
  for (const auto &[name, row] : census)
    std::printf("%-24s %8llu %8llu %8llu %8llu %8llu %8llu %8llu %8llu %8llu\n", name.c_str(),
                static_cast<unsigned long long>(row.items), static_cast<unsigned long long>(row.vertices),
                static_cast<unsigned long long>(row.cull[0]), static_cast<unsigned long long>(row.cull[1]),
                static_cast<unsigned long long>(row.cull[2]), static_cast<unsigned long long>(row.cull[3]),
                static_cast<unsigned long long>(row.cull[4]), static_cast<unsigned long long>(row.polygons),
                static_cast<unsigned long long>(row.polygon_vertices));
  std::printf("\nscreen area of the drawn strip triangles, strip parity folded in\n");
  for (const auto &[name, sides] : facing)
    std::printf("%-24s positive %8llu  negative %8llu  zero %8llu\n", name.c_str(),
                static_cast<unsigned long long>(sides.positive), static_cast<unsigned long long>(sides.negative),
                static_cast<unsigned long long>(sides.zero));
  std::printf("\ndifferences by cause: %s\n", causes.empty() ? "none" : "");
  for (const auto &[cause, count] : causes) std::printf("  %8llu  %s\n", static_cast<unsigned long long>(count), cause.c_str());
  return causes.empty() && not_compared.empty() && polygon_mismatch == 0 && items != 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char **argv) {
  if (argc >= 4 && std::strcmp(argv[1], "compare") == 0) {
    int list_limit = 0;
    if (argc >= 6 && std::strcmp(argv[4], "--list") == 0) list_limit = std::atoi(argv[5]);
    return command_compare(argv[2], argv[3], list_limit);
  }
  std::fprintf(stderr, "usage: gt4_coregs3_course compare <tap.gt4tap> <capture.gt4scene> [--list <n>]\n");
  return 2;
}
