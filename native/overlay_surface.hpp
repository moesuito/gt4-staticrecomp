// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: what the game's side hands to the renderer for the screen, on top of the picture. The emulation thread writes the menu's
// shapes and the wanted performance display; the thread that draws the picture reads them. Header only and free of Vulkan and
// Windows, so the renderer does not link the menu, nor the menu the renderer.
#pragma once

#include "overlay_shapes.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace gt4::overlay {

// The menu's frame. The menu shows a new one for every picture while it is open; closed, reading costs one atomic load.
class Surface {
public:
  struct Frame {
    std::vector<Shape> shapes;
    Atlas atlas;
    bool visible = false;
    std::uint64_t revision = 0;
  };

  void show(const std::vector<Shape> &shapes, const Atlas &atlas) {
    const std::lock_guard<std::mutex> lock(mutex_);
    frame_.shapes = shapes;
    if (frame_.atlas.revision != atlas.revision) frame_.atlas = atlas;
    frame_.visible = true;
    revision_.store(++frame_.revision, std::memory_order_release);
  }
  void hide() {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!frame_.visible) return;
    frame_.visible = false;
    revision_.store(++frame_.revision, std::memory_order_release);
  }
  // Brings `held` up to date.
  void update(Frame &held) const {
    if (revision_.load(std::memory_order_acquire) == held.revision) return;
    const std::lock_guard<std::mutex> lock(mutex_);
    held.shapes = frame_.shapes;
    if (held.atlas.revision != frame_.atlas.revision) held.atlas = frame_.atlas;
    held.visible = frame_.visible;
    held.revision = frame_.revision;
  }

private:
  mutable std::mutex mutex_;
  Frame frame_;
  std::atomic<std::uint64_t> revision_{0};
};

inline Surface &menu_surface() {
  static Surface surface;
  return surface;
}

// The performance display asked for while the game runs: the values of the launcher's row. kFromStart: nothing asked, so what
// GT4_HW_HUD said at the start stays.
inline constexpr int kFromStart = -1, kHudOff = 0, kHudFps = 1, kHudFull = 2;
inline std::atomic<int> &performance_display_request() {
  static std::atomic<int> request{kFromStart};
  return request;
}

}  // namespace gt4::overlay
