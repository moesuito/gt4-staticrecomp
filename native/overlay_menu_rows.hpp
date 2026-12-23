// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218, TASK-222: the menu's rows for the running game: what each one says, reads and changes (docs/tasks/RC18-OVERLAY-MENU.md).
#pragma once

#include "controls.hpp"
#include "live_graphics.hpp"
#include "overlay_menu.hpp"
#include "overlay_menu_scales.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace gt4::overlay_menu {

// What the rows change that belongs to the window, the devices or the renderer. Everything else is a switch of its own module.
struct GameControls {
  std::function<void()> resume;                                              // closes the menu
  std::function<void(const std::string &id, const std::string &value)> remember;  // Host::remember
  std::function<bool()> fullscreen;
  std::function<void(bool)> set_fullscreen;
  gt4::controls::ControlMap analog;  // the dead zones and curves the game started with
  std::function<void(const std::string &id, const std::string &value)> set_analog;  // gt4::controls::set_analog's id and value
  std::function<double()> force_strength;  // null: no wheel
  std::function<void(double)> set_force_strength;
  std::function<Language()> language;
  std::function<void(Language)> set_language;
  std::function<void()> quit;
  int performance_display = 0;  // overlay::kHudOff.. as the game started
  // The renderer's settings (none: it cannot change them now). Every change gives all of them; a new scale waits until the menu
  // closes (Ports::finish).
  std::optional<gt4::live::Graphics> graphics;
  std::function<void(const gt4::live::Graphics &)> set_graphics;
  std::vector<RenderScale> scales;  // to choose from; empty: 1x to 8x
  bool has_textures = false;        // there is a folder with texture packs
  int frame_rate = 0;               // 60 or 30 in races; 0: it cannot change now
  std::function<void(int)> set_frame_rate;
};

inline constexpr const char *kFullscreenRow = "fullscreen", *kZoomRow = "camera_zoom", *kSteeringRow = "lstick_curve", *kScaleRow = "render_scale";

// The menu's pages; Row::page is an index of them.
enum Page { kGamePage, kPicturePage, kControlsPage };
std::vector<Text> game_pages();

// A row whose feature this game or this session does not have is left out.
std::vector<Row> game_rows(const GameControls &controls);

// The multipliers of the scale row, in its order.
std::vector<RenderScale> scale_choices(const GameControls &controls);

// The camera zoom as a percentage, from and to the steps of fov_adjust (128 to 100%).
int zoom_percent();
void set_zoom_percent(int percent);

}  // namespace gt4::overlay_menu
