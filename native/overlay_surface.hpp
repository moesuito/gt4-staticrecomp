// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: what the game's side hands to the renderer for the screen, on top of the picture. The emulation thread writes the menu's
// pixels and the wanted performance display; the thread that draws the picture reads them. Header only and free of Vulkan and
// Windows, so the renderer does not link the menu, nor the menu the renderer.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace gt4::overlay {

// One panel, centred in the window. A copy travels only when it changed.
class Surface {
public:
  struct Picture {
    std::vector<std::uint32_t> pixels;  // premultiplied 0xAABBGGRR
    int width = 0, height = 0;
    bool visible = false;
    std::uint64_t revision = 0;
  };

  void show(const std::vector<std::uint32_t> &pixels, int width, int height) {
    const std::lock_guard<std::mutex> lock(mutex_);
    picture_.pixels = pixels;
    picture_.width = width;
    picture_.height = height;
    picture_.visible = true;
    revision_.store(++picture_.revision, std::memory_order_release);
  }
  void hide() {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!picture_.visible) return;
    picture_.visible = false;
    revision_.store(++picture_.revision, std::memory_order_release);
  }
  // Brings `held` up to date. True when it changed. One atomic load when nothing did, which is every frame of a race.
  bool update(Picture &held) const {
    if (revision_.load(std::memory_order_acquire) == held.revision) return false;
    const std::lock_guard<std::mutex> lock(mutex_);
    held = picture_;
    return true;
  }

private:
  mutable std::mutex mutex_;
  Picture picture_;
  std::atomic<std::uint64_t> revision_{0};
};

// The menu's panel.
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
