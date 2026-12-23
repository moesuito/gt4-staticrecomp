// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the menu's rows for the running game: what each one says, reads and changes (docs/tasks/RC18-OVERLAY-MENU.md).
#pragma once

#include "controls.hpp"
#include "overlay_menu.hpp"

#include <functional>
#include <string>
#include <vector>

namespace gt4::overlay_menu {

// What the rows change that belongs to the window. Everything else is a switch of its own module.
struct GameControls {
  std::function<void()> resume;                                              // closes the menu
  std::function<void(const std::string &id, const std::string &value)> remember;  // Host::remember
  std::function<bool()> fullscreen;
  std::function<void(bool)> set_fullscreen;
  gt4::controls::Curve steering_curve = gt4::controls::Curve::linear;  // as the game started
  std::function<void(gt4::controls::Curve)> set_steering_curve;
  std::function<double()> force_strength;  // null: no wheel
  std::function<void(double)> set_force_strength;
  std::function<Language()> language;
  std::function<void(Language)> set_language;
  std::function<void()> quit;
  int performance_display = 0;  // overlay::kHudOff.. as the game started
};

inline constexpr const char *kFullscreenRow = "fullscreen", *kZoomRow = "camera_zoom", *kSteeringRow = "lstick_curve";

// A row whose feature this game or this session does not have is left out.
std::vector<Row> game_rows(const GameControls &controls);

// The camera zoom as a percentage, from and to the steps of fov_adjust (128 to 100%).
int zoom_percent();
void set_zoom_percent(int percent);

}  // namespace gt4::overlay_menu
