// TASK-090: which part of the scene each VIF1 packet belongs to, carried from the shape call to the VU1 worker.
//
// The EE hooks see every shape call before its display list exists; the packets of its items reach the VU1 path later, when the
// DMA chain runs, in the same order. This keeps the calls' item addresses in a queue and matches the packets against it, so the
// worker knows the pass (course, cars, sky, ...) of what it is about to run. A chain also carries packets that are no item
// (matrices, GS state, program starts): they keep the class of the item before them.
//
// Two uses, both off by default and neither visible to the game:
//   GT4_COREGS3_PASS_COST=1        time of the VU1 path, packets and PATH1 output of each pass, printed at the end;
//                                  GT4_COREGS3_PASS_COST_FROM=<VBlank> leaves out what runs before (the menus);
//   GT4_COREGS3_DROP_PASSES=5,2    throws away what VU1 draws for these passes (PassId numbers). A measurement of what a pass
//                                  costs the GS side: the pass is missing from the picture on purpose.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <unordered_map>

#include "coregs3_scene.hpp"

namespace gt4::coregs3::routing {

// EE thread. The queue of item addresses in call order.
class ItemQueue {
 public:
  void push(std::uint32_t address, std::uint32_t pass);
  // The pass of a packet at `address`: the first queued item with it, which leaves the queue with everything before it.
  // A packet that is no queued item returns the class of the last match (kPassUnknown at the start).
  std::uint32_t classify(std::uint32_t address);
  // A frame boundary: items queued two boundaries ago and never matched are dropped.
  void next_frame();
  std::uint64_t matched() const { return matched_; }
  std::uint64_t skipped() const { return skipped_; }  // items passed over or expired without a packet
  std::size_t size() const { return items_.size(); }

 private:
  struct Item {
    std::uint32_t address, pass;
    std::uint64_t frame;
  };
  void drop_front();
  std::deque<Item> items_;
  std::unordered_map<std::uint32_t, std::uint32_t> waiting_;  // address -> copies in the queue
  std::uint64_t frame_ = 0, matched_ = 0, skipped_ = 0;
  std::uint32_t current_ = kPassUnknown;
};

// "5,2" -> bit set of passes; false for a text that is no list of PassId numbers.
bool parse_passes(const char *text, std::uint32_t &mask);

void configure_from_environment();
bool active() noexcept;  // one load; everything below is called only when it is true

void note_item(std::uint32_t address, std::uint32_t pass);
std::uint32_t classify_packet(std::uint32_t address);
void next_frame(std::uint64_t vblank);

// Worker thread, around each packet of a batch.
void worker_begin(std::uint32_t pass) noexcept;
void worker_end() noexcept;
// Worker thread, for each PATH1 emission: counts it; true when it must be thrown away.
bool worker_path1(std::uint32_t qwc) noexcept;

void print_report(std::FILE *out);

}  // namespace gt4::coregs3::routing
