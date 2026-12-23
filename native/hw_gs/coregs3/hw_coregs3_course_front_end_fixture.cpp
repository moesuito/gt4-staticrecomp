// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// hw_coregs3_course_front_end: CoreGS 2.0's front end given track items as course records against the same items as the GIF
// packets VU1 would kick, mixed with ordinary packets and register writes. The batches must hold the same triangles in the
// same order, bit for bit, once the course items are expanded by the rule the shader follows (front_end_draws). No GPU.
#include "coregs3_course_item.hpp"
#include "hw_front_end.hpp"

#include <cstdio>
#include <cstring>

namespace {

using namespace hwgs;
namespace course = gt4::coregs3::course;

int g_failures = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    if (++g_failures <= 20) std::printf("FAIL: %s\n", what.c_str());
}

struct Triangle {
    std::array<Vertex, 3> vertex;
    uint64_t test = 0;  // a register that tells the batches apart
};

bool SameBits(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }
bool Same(const Vertex& a, const Vertex& b) {
    return a.x4 == b.x4 && a.y4 == b.y4 && a.z == b.z && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a && a.fog == b.fog &&
           SameBits(a.q, b.q) && SameBits(a.s, b.s) && SameBits(a.t, b.t);
}

// Collects every drawn triangle of the stream, course items expanded in their places.
class Collector final : public BatchSink, public SyncSink, public TransferSink {
public:
    std::vector<Triangle> triangles;
    uint64_t courseItems = 0, batches = 0;
    bool rectHolds = true;

    void OnBatch(Batch&& batch) override {
        ++batches;
        size_t next = 0;
        const auto prims = [&](size_t end) {
            for (; next < end; ++next) {
                const PrimRecord& record = batch.prims[next];
                if (record.count != 3) continue;
                Triangle t;
                for (uint32_t k = 0; k < 3; ++k) t.vertex[k] = batch.vertices[record.first + k];
                t.test = batch.state.ctx.test;
                triangles.push_back(t);
            }
        };
        const course::GpuCourseBatch& data = batch.course.data;
        for (size_t i = 0; i < data.items.size(); ++i) {
            prims(batch.course.primsBefore[i]);
            Expand(batch, data, data.items[i]);
            ++courseItems;
        }
        prims(batch.prims.size());
    }
    bool OnSync(SyncKind, uint32_t, uint32_t) override { return false; }
    void InvalidateDestination(const UploadCommit&) override {}
    void CommitUpload(const UploadCommit&, const uint8_t*, size_t) override {}
    void LocalToLocalMove(const LocalMoveCommit&) override {}
    void BeginLocalToHost(const LocalToHostSetup&) override {}

private:
    void Expand(const Batch& batch, const course::GpuCourseBatch& data, const course::GpuCourseItem& item) {
        course::CourseRecord record;
        record.constants = data.constants[item.constants];
        record.vertex_count = item.vertex_count;
        record.output = item.program & 7u;
        record.strip_start = item.strip_start;
        course::CourseResult result;
        std::string error;
        check(course::run_course_record(record, &data.vertices[item.first_vertex], result, error), "an item in a batch runs: " + error);
        course::CourseWindow window;
        window.offset_x = static_cast<int32_t>(item.xy_offset & 0xFFFFu);
        window.offset_y = static_cast<int32_t>(item.xy_offset >> 16);
        window.x0 = static_cast<int32_t>(item.scissor_x & 0xFFFFu), window.x1 = static_cast<int32_t>(item.scissor_x >> 16);
        window.y0 = static_cast<int32_t>(item.scissor_y & 0xFFFFu), window.y1 = static_cast<int32_t>(item.scissor_y >> 16);
        window.cull_uncovered = (item.flags & course::kCullUncovered) != 0;
        for (size_t v = 2; v < result.strip.size(); ++v) {
            const course::CourseVertex* corner = &result.strip[v - 2];
            if (corner[2].adc()) continue;
            const uint32_t x[3] = {corner[0].x(), corner[1].x(), corner[2].x()}, y[3] = {corner[0].y(), corner[1].y(), corner[2].y()};
            course::CourseRect rect;
            if (!course::front_end_draws(window, x, y, rect)) continue;
            const PixelRect drawn{rect.x0, rect.y0, rect.x1, rect.y1};
            rectHolds = rectHolds && !IntersectRects(drawn, batch.course.rect).Empty() &&
                        UnionRects(drawn, batch.course.rect).x1 == batch.course.rect.x1 && UnionRects(drawn, batch.course.rect).y1 == batch.course.rect.y1 &&
                        UnionRects(drawn, batch.course.rect).x0 == batch.course.rect.x0 && UnionRects(drawn, batch.course.rect).y0 == batch.course.rect.y0;
            Triangle t;
            for (int k = 0; k < 3; ++k) {
                Vertex& out = t.vertex[static_cast<size_t>(k)];
                out.x4 = static_cast<int32_t>(x[k]) - window.offset_x;
                out.y4 = static_cast<int32_t>(y[k]) - window.offset_y;
                out.z = corner[k].z();
                out.r = static_cast<uint8_t>(corner[k].rgba[0]), out.g = static_cast<uint8_t>(corner[k].rgba[1]);
                out.b = static_cast<uint8_t>(corner[k].rgba[2]), out.a = static_cast<uint8_t>(corner[k].rgba[3]);
                out.fog = static_cast<uint8_t>(corner[k].fog());
                out.s = BitsToFloat(corner[k].stq[0]), out.t = BitsToFloat(corner[k].stq[1]);
                out.q = BitsToFloat(corner[k].stq[2] == 0 ? 0x00800000u : corner[k].stq[2]);
            }
            t.test = batch.state.ctx.test;
            triangles.push_back(t);
        }
    }
};

struct Side {
    explicit Side(FrontEndOptions options) : front(options, sink, sink, sink) {
        front.SetCourseReference({&course::run_course_record, &course::scan_course_depths});
    }
    Collector sink;
    FrontEnd front;
};

void Registers(FrontEnd& front, uint32_t variant, uint32_t psm) {
    front.WriteRegister(reg::kScissorOne, 639ull << 16 | 447ull << 48);
    front.WriteRegister(reg::kXyoffsetOne, 1728ull * 16 | (1824ull * 16) << 32);
    front.WriteRegister(reg::kFrameOne, 10ull << 16);
    front.WriteRegister(reg::kZbufOne, 140ull);
    front.WriteRegister(reg::kTestOne, 0x50000ull | variant << 4);
    front.WriteRegister(reg::kTex0One, 0x2000ull | 8ull << 14 | static_cast<uint64_t>(psm) << 20 | 8ull << 26 | 8ull << 30 | 1ull << 34);
    front.WriteRegister(reg::kPrmodecont, 1);
}

// The packet VU1 kicks for a record.
std::vector<Qword> PacketOf(const course::CourseItemRead& item) {
    course::CourseResult result;
    std::string error;
    check(course::run_course_record(item.record, item.vertices.data(), result, error), "the reference runs: " + error);
    std::vector<Qword> packet{{item.record.vertex_count | 0x8000ull | 1ull << 46 | static_cast<uint64_t>(item.record.prim) << 47 | 3ull << 60, 0x412u}};
    const auto pack = [](const course::Qword& q) { return Qword{q[0] | static_cast<uint64_t>(q[1]) << 32, q[2] | static_cast<uint64_t>(q[3]) << 32}; };
    for (const course::CourseVertex& v : result.strip) {
        packet.push_back(pack(v.stq));
        packet.push_back(pack(v.rgba));
        packet.push_back(pack(v.xyzf));
    }
    return packet;
}

// A random item as the reader of step 3 gives it, or false when it would keep the microcode.
bool MakeItem(uint32_t number, std::mt19937& random, bool flatDepth, course::CourseItemRead& out) {
    course::RandomCourseItem item = course::random_course_item(number, random);
    if (item.vertices.size() < 3) return false;
    item.constants.offset[0] = 0x45000000u, item.constants.offset[1] = 0x45000000u;  // 2048, 2048: GT4's window centre
    if (flatDepth) item.constants.scale[2] = 0;                                      // every Z is the offset's
    std::vector<uint8_t> memory(16384);
    const auto put = [&](uint32_t at, const course::Qword& q) { std::memcpy(memory.data() + at * 16u, q.data(), 16); };
    for (uint32_t v = 0; v < item.vertices.size(); ++v) {
        put(v, {item.vertices[v].position[0], item.vertices[v].position[1], item.vertices[v].position[2], 0});
        const uint32_t table = v == 0 ? static_cast<uint32_t>(item.strips.size()) : v <= item.strips.size() ? 3 * (item.strips[v - 1] - 2) : 0;
        put(0x40 + v, {item.vertices[v].uv[0], item.vertices[v].uv[1], 0, table});
        put(0x80 + v, item.vertices[v].colour);
    }
    put(0xC0, {0x8000u | static_cast<uint32_t>(item.vertices.size()), 0x301E4000u, 0x412u, 0});
    item.stub.loads_constants = false;
    return course::read_course_item(memory.data(), 0, item.stub, item.constants, out) == course::CourseRefusal::none;
}

void TestStreams(const char* name, bool cullUncovered, uint32_t psm, uint32_t flatEvery, bool expectNative) {
    FrontEndOptions options;
    options.vertexTrace = false;
    options.cullUncovered = cullUncovered;
    Side packets(options), records(options);
    std::mt19937 random(77);
    uint64_t items = 0;
    for (Side* side : {&packets, &records}) Registers(side->front, 0, psm);
    for (uint32_t n = 0; n < 24000; ++n) {
        course::CourseItemRead item;
        const bool flat = flatEvery != 0 && n % flatEvery < 12;
        if (!MakeItem(n, random, flat, item)) continue;
        ++items;
        const std::vector<Qword> packet = PacketOf(item);
        packets.front.GifTransfer(1, packet.data(), packet.size());
        const uint32_t kind = random() % 16;
        if (kind == 0) {  // the clipper's items and other programs still come as packets
            records.front.GifTransfer(1, packet.data(), packet.size());
        } else {
            check(records.front.CourseItem(item.record, item.vertices.data()), "the front end takes the record");
        }
        for (Side* side : {&packets, &records}) {
            if (kind == 1 || (flatEvery != 0 && n % flatEvery == 11)) side->front.WriteRegister(reg::kTestOne, 0x50000ull | static_cast<uint64_t>(n & 0xFFu) << 4);
            if (kind == 2) {  // a packet without PRIM, ST, RGBAQ or fog of its own: it goes on with the strip the item left
                const uint64_t x = 1900ull * 16, y = 1950ull * 16;
                side->front.WriteRegister(reg::kUv, 0);
                GifKick kick;
                kick.x = static_cast<uint32_t>(x + n % 800), kick.y = static_cast<uint32_t>(y), kick.z = 77 + n;
                side->front.Kick(kick);
                side->front.Kick(kick);
                kick.x += 900, kick.y += 700;
                side->front.Kick(kick);
            }
            if (kind == 3) side->front.FlushBatch(FlushReason::VBlank);
            if (kind == 4) side->front.WriteRegister(reg::kXyoffsetOne, (1728ull * 16 + n % 5) | (1824ull * 16 + n % 3) << 32);
            if (kind == 5) side->front.WriteRegister(reg::kScissorOne, static_cast<uint64_t>(n % 64) | (400ull + n % 240) << 16 | 447ull << 48);
        }
    }
    for (Side* side : {&packets, &records}) side->front.FlushBatch(FlushReason::VBlank);
    const auto& a = packets.sink.triangles;
    const auto& b = records.sink.triangles;
    size_t different = a.size() == b.size() ? 0 : 1;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        bool same = a[i].test == b[i].test;
        for (size_t k = 0; k < 3; ++k) same = same && Same(a[i].vertex[k], b[i].vertex[k]);
        if (!same && ++different == 1) std::printf("  %s: triangle %zu of %zu is the first that differs\n", name, i, a.size());
    }
    const CourseFrontEndCounters& c = records.front.CourseCounters();
    std::printf("%-22s items %llu, triangles %zu and %zu, in course batches %llu items, latches rebuilt %llu, constant depth %llu, different %zu\n", name,
                static_cast<unsigned long long>(items), a.size(), b.size(), static_cast<unsigned long long>(records.sink.courseItems),
                static_cast<unsigned long long>(c.latchesRebuilt),
                static_cast<unsigned long long>(c.expandedItems[static_cast<size_t>(CourseExpansion::ConstantDepth)]), different);
    check(different == 0 && !a.empty(), std::string(name) + ": the same triangles in the same order");
    check(records.sink.rectHolds, std::string(name) + ": the rectangle holds what the items draw");
    check((records.sink.courseItems != 0) == expectNative, std::string(name) + ": items reach the graphics card or not, as expected");
    if (expectNative) check(c.latchesRebuilt != 0, std::string(name) + ": what an item leaves behind was read");
    if (flatEvery != 0) check(c.expandedItems[static_cast<size_t>(CourseExpansion::ConstantDepth)] != 0, std::string(name) + ": batches of one depth were expanded");
}

}  // namespace

int main() {
    TestStreams("at scale", false, 0x14, 0, true);
    TestStreams("1x", true, 0x14, 0, true);
    TestStreams("batches of one depth", false, 0x13, 40, true);
    TestStreams("direct-colour texture", false, 0x00, 0, false);
    std::printf(g_failures == 0 ? "hw_coregs3_course_front_end: all checks passed\n" : "hw_coregs3_course_front_end: %d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
