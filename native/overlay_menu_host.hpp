// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: the menu in the running game (docs/tasks/RC18-OVERLAY-MENU.md). It opens the menu, holds the game still while it is open,
// turns the controller, wheel, keyboard and mouse into menu keys, and saves what changed. The window, the devices and the renderer
// come in as ports, so the fixture drives the whole thing without any of them. One thread: the emulation thread.
#pragma once

#include "menu_changes.hpp"
#include "overlay_menu.hpp"
#include "overlay_menu_scene.hpp"
#include "pad_mapping.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gt4::overlay_menu {

// The menu keys held now, plus the mouse in window pixels.
struct Inputs {
  std::array<bool, KeyRepeat::kKeys> keys{};  // indexed by Key
  bool toggle_key = false;                    // F1
  int mouse_x = 0, mouse_y = 0;
  bool mouse_button = false;
  // The device these keys came from; none when nothing is held.
  std::optional<Buttons> buttons;
};

struct Ports {
  // The window's messages. False: the window is gone, leave at once.
  std::function<bool()> pump;
  // Every input that drives the menu. Without focus: nothing held.
  std::function<Inputs()> read;
  // The window's client size.
  std::function<void(int &width, int &height)> window_size;
  // Everything the frame still owed is handed to the renderer (the VU1 worker's output). Once, before the first repaint.
  std::function<void()> settle;
  std::function<void(const Scene &scene)> show;
  std::function<void()> hide;
  std::function<void()> repaint;
  // Waits for the next picture; returns the seconds since the last wait.
  std::function<float()> wait;
  // TASK-222: after the menu closed, what must be done before the game goes on (a new scale and its shaders). Asked for every picture
  // until it gives nothing. `total` 0: not known yet.
  struct Work {
    int done = 0, total = 0;
  };
  std::function<std::optional<Work>()> finish;
  std::function<void()> skip;  // Back meanwhile
  // The game is about to stop (true) or go on (false): rumble, forces, pacing.
  std::function<void(bool held)> held;
  // False refuses to open now (the achievements' hardcore rules).
  std::function<bool()> may_open;
  // Writes game-changes.toml; false when it could not.
  std::function<bool(const std::string &text)> save;
};

// GT4_MENU_LANGUAGE ("pt-BR", "en-US"), else the Windows display language: Portuguese for any Portuguese, English otherwise.
Language menu_language(const char *setting, bool windows_is_portuguese);

// Menu keys from a PS2 pad state: D-pad or left stick, Cross accepts, Circle goes back.
void add_pad_keys(const gt4::pad::PadState &pad, Inputs &inputs);
// The same from the wheel's buttons and hat (gt4::usb::DfpInput).
void add_wheel_keys(std::uint16_t buttons, std::uint8_t hat, Inputs &inputs);

// GT4_MENU_TEST=<vblank>:<keys>, for a bench: opens the menu at that VBlank and presses the keys (u d l r, a accept, b back, p n the
// previous and the next page, a dot waits), each held and released for kStepFrames menu frames. At the end the menu closes if it is still open.
class TestScript {
public:
  static constexpr int kStepFrames = 6;
  // False for an unset or malformed text: no test.
  bool parse(const char *text);
  bool active() const { return !keys_.empty(); }
  std::uint64_t vblank() const { return vblank_; }
  // The keys of the next menu frame; false once the script is over.
  bool next(Inputs &inputs);

private:
  std::uint64_t vblank_ = 0;
  std::string keys_;
  std::size_t frame_ = 0;
};

class Host {
public:
  Host(std::vector<Row> rows, Language language, Ports ports, std::vector<Text> pages = {});

  // Every VBlank with what the devices say (`wheel_buttons`: gt4::usb::DfpInput). Returns what the game may see: without Select and
  // Start while they are held together to open the menu, and without the buttons that were down when the menu closed, until they are
  // released.
  gt4::pad::PadState filter(const gt4::pad::PadState &pad, std::uint16_t wheel_buttons, bool toggle_key);
  // The wheel's buttons to keep from the game, after filter().
  std::uint16_t hidden_wheel_buttons() const { return hidden_wheel_; }

  // Right after a guest frame was handed to the renderer: when the menu was asked for, holds the game here until it closes.
  void after_frame();

  // Changes of an earlier session that the launcher has not taken yet: written again with the new ones.
  void keep(gt4::menu_changes::Changes changes) { changes_ = std::move(changes); }
  // For the rows' callbacks: a setting changed in the menu; saved when the menu closes.
  void remember(const std::string &launcher_id, const std::string &value);
  Menu &menu() { return menu_; }
  void request_open() { wanted_ = true; }
  std::uint64_t times_held() const { return times_held_; }

private:
  void hold();
  void mouse(const Inputs &inputs);
  void finish_work(const Inputs &inputs);

  Menu menu_;
  Scene scene_;
  Ports ports_;
  Buttons buttons_ = Buttons::keyboard;
  OpenGesture gesture_;
  KeyRepeat repeat_;
  bool wanted_ = false, toggle_was_down_ = false;
  std::uint16_t swallowed_ = 0, swallowed_wheel_ = 0;  // buttons kept from the game until released
  std::uint16_t hidden_wheel_ = 0;
  int mouse_x_ = -1, mouse_y_ = -1;
  bool mouse_was_down_ = false;
  gt4::menu_changes::Changes changes_;
  bool unsaved_ = false;
  std::uint64_t times_held_ = 0;
  std::optional<View> busy_;  // TASK-222: shown instead of the menu while finish() works
};

}  // namespace gt4::overlay_menu
