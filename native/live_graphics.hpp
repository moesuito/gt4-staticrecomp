// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-222: the graphics settings that change while the game runs (docs/tasks/RC18-LIVE-SETTINGS.md). The menu's rows change a copy
// and hand it to the renderer while the game is held still, so nothing is being drawn then. Header only and free of Vulkan and
// Windows: the menu, the renderer and the fixtures share it.
#pragma once

#include <atomic>
#include <cstdlib>
#include <cstring>

namespace gt4::live {

inline constexpr int kMaxScale = 12;  // GT4_HW_SCALE

struct Graphics {
  int scale = 1;                    // the internal multiplier: 1 is the game's own 640 x 448
  bool flares = true;               // light flares and sun glare
  bool road_sheen = true;
  bool full_effect_targets = true;  // the small effect pictures at the internal scale; off: at 1x
  bool fxaa = false;
  int sharpening = 0;               // FSR1 RCAS: 0 off, 1 mild, 2 medium, 3 strong
  bool textures = false;            // the player's texture packs
  bool vsync = true;
  bool operator==(const Graphics &) const = default;
};

// RCAS sharpness in stops, as GT4_CORE2_FSR_SHARPNESS takes it (0 is the strongest).
inline constexpr const char *kSharpeningStops[] = {"", "2", "0.2", "0"};

namespace detail {
inline const char *variable(const char *name) {
#pragma warning(suppress : 4996)
  const char *value = std::getenv(name);
  return value != nullptr && *value != '\0' ? value : nullptr;
}
inline bool is_set(const char *name) {
  const char *value = variable(name);
  return value != nullptr && std::strcmp(value, "0") != 0;
}
}  // namespace detail

// What the session started with, from the launcher's variables. The renderer reads the same ones.
inline Graphics from_environment() {
  using detail::is_set, detail::variable;
  Graphics graphics;
  if (const char *scale = variable("GT4_HW_SCALE")) graphics.scale = std::atoi(scale);
  if (graphics.scale < 1 || graphics.scale > kMaxScale) graphics.scale = 1;
  const bool performance = is_set("GT4_CORE2_PERFORMANCE");
  const auto off = [&](const char *name) { return variable(name) != nullptr ? is_set(name) : performance; };
  graphics.flares = variable("GT4_GS_HIDE_FLARES") != nullptr ? !is_set("GT4_GS_HIDE_FLARES") : !off("GT4_CORE2_PERF_FLARES");
  graphics.road_sheen = !off("GT4_CORE2_PERF_ROAD_SHEEN");
  graphics.full_effect_targets = !off("GT4_CORE2_EFFECTS_1X");
  if (const char *filter = variable("GT4_HW_POSTFX")) graphics.fxaa = std::strstr(filter, "fxaa") != nullptr;
  if (const char *stops = variable("GT4_CORE2_FSR_SHARPNESS")) {
    const double value = std::atof(stops);
    graphics.sharpening = value >= 1.0 ? 1 : value > 0.0 ? 2 : 3;
  }
  graphics.textures = variable("GT4_HW_TEXTURES") != nullptr;
  if (const char *mode = variable("GT4_PRESENT_MODE")) graphics.vsync = std::strcmp(mode, "immediate") != 0;
  return graphics;
}

// The shaders of a new scale, compiled while the menu shows how far it is. `total` 0: nothing to compile, or not known yet.
struct ShaderWork {
  std::atomic<int> done{0}, total{0};
  std::atomic<bool> stop{false};
};

}  // namespace gt4::live
