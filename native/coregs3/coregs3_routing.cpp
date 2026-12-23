#include "coregs3_routing.hpp"

#include <atomic>
#include <cstdlib>
#include <stdexcept>

#include "../perf_clock.hpp"

namespace gt4::coregs3::routing {
namespace {

static_assert(kPassCount <= 32, "the pass set is one 32-bit word");

struct PassCost {
  std::uint64_t packets = 0, us = 0, path1_calls = 0, path1_qwc = 0;
};

struct State {
  bool on = false, cost = false;
  std::uint32_t drop = 0;
  std::uint64_t from = 0;              // EE thread
  std::atomic<bool> counting{true};   // the EE opens it at `from`; the worker is at most a frame behind
  ItemQueue queue;                              // EE thread
  std::array<PassCost, kPassCount> costs = {};  // worker thread; read after it stopped
  std::uint32_t worker_pass = kPassUnknown;
  std::uint64_t worker_start = 0;
};
State g_state;

}  // namespace

void ItemQueue::push(std::uint32_t address, std::uint32_t pass) {
  items_.push_back({address, pass, frame_});
  ++waiting_[address];
}

void ItemQueue::drop_front() {
  const auto found = waiting_.find(items_.front().address);
  if (--found->second == 0) waiting_.erase(found);
  items_.pop_front();
}

std::uint32_t ItemQueue::classify(std::uint32_t address) {
  if (waiting_.find(address) == waiting_.end()) return current_;
  while (items_.front().address != address) {
    drop_front();
    ++skipped_;
  }
  current_ = items_.front().pass;
  drop_front();
  ++matched_;
  return current_;
}

void ItemQueue::next_frame() {
  ++frame_;
  while (!items_.empty() && items_.front().frame + 2 <= frame_) {
    drop_front();
    ++skipped_;
  }
}

bool parse_passes(const char *text, std::uint32_t &mask) {
  mask = 0;
  if (text == nullptr || *text == '\0') return false;
  std::uint32_t found = 0;
  for (const char *at = text;;) {
    if (*at < '0' || *at > '9') return false;
    std::uint32_t pass = 0;
    while (*at >= '0' && *at <= '9') {
      pass = pass * 10u + static_cast<std::uint32_t>(*at++ - '0');
      if (pass >= kPassCount) return false;
    }
    found |= 1u << pass;
    if (*at == '\0') break;
    if (*at++ != ',') return false;
  }
  mask = found;
  return true;
}

void configure_from_environment() {
  State &s = g_state;
  const char *cost = std::getenv("GT4_COREGS3_PASS_COST");
  s.cost = cost != nullptr && cost[0] == '1' && cost[1] == '\0';
  if (const char *drop = std::getenv("GT4_COREGS3_DROP_PASSES")) {
    if (!parse_passes(drop, s.drop)) throw std::runtime_error("GT4_COREGS3_DROP_PASSES takes PassId numbers, for example 5 or 5,2");
    std::fprintf(stderr, "[coregs3] GT4_COREGS3_DROP_PASSES=%s: these parts of the picture are missing on purpose (measurement only)\n", drop);
  }
  if (const char *from = std::getenv("GT4_COREGS3_PASS_COST_FROM")) s.from = std::strtoull(from, nullptr, 10);
  s.counting = s.from == 0;
  s.on = s.cost || s.drop != 0;
}

bool active() noexcept { return g_state.on; }
void note_item(std::uint32_t address, std::uint32_t pass) { g_state.queue.push(address, pass < kPassCount ? pass : kPassUnknown); }
std::uint32_t classify_packet(std::uint32_t address) { return g_state.queue.classify(address); }
void next_frame(std::uint64_t vblank) {
  State &s = g_state;
  s.queue.next_frame();
  if (vblank >= s.from) s.counting.store(true, std::memory_order_relaxed);
}

void worker_begin(std::uint32_t pass) noexcept {
  State &s = g_state;
  s.worker_pass = pass < kPassCount ? pass : kPassUnknown;
  if (s.cost) s.worker_start = gt4::perf::scope_wall_us();
}

void worker_end() noexcept {
  State &s = g_state;
  if (!s.counting.load(std::memory_order_relaxed)) return;
  PassCost &cost = s.costs[s.worker_pass];
  ++cost.packets;
  if (s.cost) cost.us += gt4::perf::scope_wall_us() - s.worker_start;
}

bool worker_path1(std::uint32_t qwc) noexcept {
  State &s = g_state;
  if (s.counting.load(std::memory_order_relaxed)) {
    PassCost &cost = s.costs[s.worker_pass];
    ++cost.path1_calls;
    cost.path1_qwc += qwc;
  }
  return ((s.drop >> s.worker_pass) & 1u) != 0;
}

void print_report(std::FILE *out) {
  const State &s = g_state;
  if (!s.on) return;
  std::uint64_t us = 0, qwc = 0;
  for (const PassCost &cost : s.costs) us += cost.us, qwc += cost.path1_qwc;
  std::fprintf(out, "[coregs3] pass cost: items matched=%llu skipped=%llu waiting=%zu\n",
               static_cast<unsigned long long>(s.queue.matched()), static_cast<unsigned long long>(s.queue.skipped()), s.queue.size());
  for (std::uint32_t pass = 0; pass < kPassCount; ++pass) {
    const PassCost &cost = s.costs[pass];
    if (cost.packets == 0) continue;
    std::fprintf(out, "[coregs3] pass %2u %-12s packets=%llu vu1_ms=%.1f (%.1f%%) path1_calls=%llu path1_mib=%.1f (%.1f%%)%s\n", pass, pass_name(pass),
                 static_cast<unsigned long long>(cost.packets), static_cast<double>(cost.us) / 1000.0,
                 us != 0 ? 100.0 * static_cast<double>(cost.us) / static_cast<double>(us) : 0.0, static_cast<unsigned long long>(cost.path1_calls),
                 static_cast<double>(cost.path1_qwc) / 65536.0, qwc != 0 ? 100.0 * static_cast<double>(cost.path1_qwc) / static_cast<double>(qwc) : 0.0,
                 ((s.drop >> pass) & 1u) != 0 ? " dropped" : "");
  }
}

}  // namespace gt4::coregs3::routing
