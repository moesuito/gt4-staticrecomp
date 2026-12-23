// coregs3_routing.hpp: the packets of a chain find the pass of the shape call that queued them.
#include "coregs3_routing.hpp"

#include <cstdio>

using namespace gt4::coregs3;
using routing::ItemQueue;

namespace {
int g_failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}
}  // namespace

int main() {
  {
    ItemQueue queue;
    check(queue.classify(0x1000) == kPassUnknown, "nothing queued: unknown");
    queue.push(0x100, kPassSky);
    queue.push(0x200, kPassCourse);
    queue.push(0x100, kPassReflection);  // the same mesh drawn again in another pass
    check(queue.classify(0x9000) == kPassUnknown, "a packet before the first item is unknown");
    check(queue.classify(0x100) == kPassSky, "first use of a mesh");
    check(queue.classify(0x9010) == kPassSky, "a packet between items keeps the class");
    check(queue.classify(0x200) == kPassCourse, "next item");
    check(queue.classify(0x100) == kPassReflection, "second use of the same mesh has its own pass");
    check(queue.size() == 0 && queue.matched() == 3 && queue.skipped() == 0, "all matched");
  }
  {
    ItemQueue queue;
    queue.push(0x100, kPassSky);
    queue.push(0x200, kPassCourse);
    queue.push(0x300, kPassCars);
    check(queue.classify(0x300) == kPassCars, "items without a packet are passed over");
    check(queue.skipped() == 2 && queue.size() == 0, "and counted");
    check(queue.classify(0x100) == kPassCars, "a passed item is gone");
  }
  {
    ItemQueue queue;
    queue.push(0x100, kPassSky);
    queue.next_frame();
    check(queue.classify(0x100) == kPassSky, "a chain may run in the next frame");
    queue.push(0x200, kPassCourse);
    queue.next_frame();
    queue.next_frame();
    check(queue.size() == 0 && queue.skipped() == 1, "an item never drawn expires");
  }
  std::uint32_t mask = 7;
  check(routing::parse_passes("5", mask) && mask == (1u << kPassCourse), "one pass");
  check(routing::parse_passes("5,2,16", mask) && mask == ((1u << 5) | (1u << 2) | (1u << 16)), "a list");
  for (const char *bad : {"", "x", "5,", ",5", "17", "5 2", "-1", "99999999999999999999"}) check(!routing::parse_passes(bad, mask) && mask == 0, bad);
  check(!routing::parse_passes(nullptr, mask), "no text");
  std::printf(g_failures == 0 ? "coregs3_routing: all checks passed\n" : "coregs3_routing: %d failures\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
