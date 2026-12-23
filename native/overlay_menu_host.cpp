// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: see overlay_menu_host.hpp.
#include "overlay_menu_host.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace gt4::overlay_menu {
namespace {

// PS2 pad bits (set_pad_buttons).
constexpr std::uint16_t kSelect = 1u << 0, kStart = 1u << 3, kUp = 1u << 4, kRight = 1u << 5, kDown = 1u << 6, kLeft = 1u << 7,
                        kCircle = 1u << 13, kCross = 1u << 14;
// The Driving Force Pro's buttons (gt4::usb::DfpInput::buttons).
constexpr std::uint16_t kWheelCross = 1u << 0, kWheelCircle = 1u << 2, kWheelSelect = 1u << 8, kWheelStart = 1u << 9;
constexpr int kLeftStickX = 2, kLeftStickY = 3;  // PadState::axes; 0 is left or up
constexpr int kStickLow = 64, kStickHigh = 192;

bool &key(Inputs &inputs, Key which) { return inputs.keys[static_cast<std::size_t>(which)]; }

}  // namespace

Language menu_language(const char *setting, bool windows_is_portuguese) {
  if (setting != nullptr && std::strcmp(setting, "pt-BR") == 0) return Language::pt_br;
  if (setting != nullptr && std::strcmp(setting, "en-US") == 0) return Language::en_us;
  return windows_is_portuguese ? Language::pt_br : Language::en_us;
}

void add_pad_keys(const gt4::pad::PadState &pad, Inputs &inputs) {
  const auto held = [&](std::uint16_t button) { return (pad.buttons & button) != 0; };
  key(inputs, Key::up) |= held(kUp) || pad.axes[kLeftStickY] < kStickLow;
  key(inputs, Key::down) |= held(kDown) || pad.axes[kLeftStickY] > kStickHigh;
  key(inputs, Key::left) |= held(kLeft) || pad.axes[kLeftStickX] < kStickLow;
  key(inputs, Key::right) |= held(kRight) || pad.axes[kLeftStickX] > kStickHigh;
  key(inputs, Key::accept) |= held(kCross);
  key(inputs, Key::back) |= held(kCircle);
}

void add_wheel_keys(std::uint16_t buttons, std::uint8_t hat, Inputs &inputs) {
  key(inputs, Key::up) |= hat == 7 || hat == 0 || hat == 1;  // clockwise from up in steps of 45 degrees, 8 at rest
  key(inputs, Key::right) |= hat >= 1 && hat <= 3;
  key(inputs, Key::down) |= hat >= 3 && hat <= 5;
  key(inputs, Key::left) |= hat >= 5 && hat <= 7;
  key(inputs, Key::accept) |= (buttons & kWheelCross) != 0;
  key(inputs, Key::back) |= (buttons & kWheelCircle) != 0;
}

bool TestScript::parse(const char *text) {
  keys_.clear();
  frame_ = 0;
  if (text == nullptr) return false;
  char *end = nullptr;
  vblank_ = std::strtoull(text, &end, 10);
  if (end == text || *end != ':' || end[1] == '\0' || std::strspn(end + 1, "udlrab.") != std::strlen(end + 1)) return false;
  keys_ = end + 1;
  return true;
}

bool TestScript::next(Inputs &inputs) {
  const std::size_t step = frame_ / (2 * kStepFrames);
  if (step >= keys_.size()) return false;
  const bool down = frame_ % (2 * kStepFrames) >= kStepFrames;  // released first: a key down when the menu opens is ignored
  ++frame_;
  static constexpr char kLetters[] = "udlrab";
  if (const char *letter = std::strchr(kLetters, keys_[step]); down && letter != nullptr) inputs.keys[static_cast<std::size_t>(letter - kLetters)] = true;
  return true;
}

Host::Host(std::vector<Row> rows, Language language, Ports ports) : menu_(std::move(rows), language), ports_(std::move(ports)) {}

gt4::pad::PadState Host::filter(const gt4::pad::PadState &pad, std::uint16_t wheel_buttons, bool toggle_key) {
  const OpenGesture::Result gesture = gesture_.update((pad.buttons & kSelect) != 0 || (wheel_buttons & kWheelSelect) != 0,
                                                      (pad.buttons & kStart) != 0 || (wheel_buttons & kWheelStart) != 0);
  if (gesture.open || (toggle_key && !toggle_was_down_)) wanted_ = true;
  toggle_was_down_ = toggle_key;

  swallowed_ &= pad.buttons;
  swallowed_wheel_ &= wheel_buttons;
  std::uint16_t hidden = swallowed_;
  hidden_wheel_ = swallowed_wheel_;
  if (gesture.hide_from_game) {
    hidden |= kSelect | kStart;
    hidden_wheel_ |= kWheelSelect | kWheelStart;
  }
  gt4::pad::PadState seen = pad;
  seen.buttons &= static_cast<std::uint16_t>(~hidden);
  for (int bit = 0; bit < 16; ++bit)
    if (hidden & (1u << bit)) seen.pressures[static_cast<std::size_t>(bit)] = 0;
  return seen;
}

void Host::after_frame() {
  if (!wanted_) return;
  wanted_ = false;
  if (ports_.may_open && !ports_.may_open()) return;
  hold();
}

void Host::remember(const std::string &launcher_id, const std::string &value) {
  changes_[launcher_id] = value;
  unsaved_ = true;
}

void Host::hold() {
  ++times_held_;
  ports_.held(true);
  ports_.settle();
  menu_.open();
  repeat_.reset();
  int width = 0, height = 0;
  std::unique_ptr<Panel> panel;
  std::uint64_t drawn = 0;
  bool window_there = true;
  mouse_was_down_ = true;  // a button already down is not a click
  mouse_x_ = mouse_y_ = -1;
  while (menu_.is_open()) {
    if (!ports_.pump()) {
      window_there = false;
      break;
    }
    int now_width = 0, now_height = 0;
    ports_.window_size(now_width, now_height);
    if (now_width > 0 && now_height > 0 && (now_width != width || now_height != height)) {
      width = now_width;
      height = now_height;
      panel = std::make_unique<Panel>(width, height);
      drawn = 0;
    }
    const Inputs inputs = ports_.read();
    bool down[KeyRepeat::kKeys];
    for (int index = 0; index < KeyRepeat::kKeys; ++index) down[index] = inputs.keys[static_cast<std::size_t>(index)];
    for (const Key pressed : repeat_.update(down)) menu_.press(pressed);
    if (inputs.toggle_key && !toggle_was_down_) menu_.close();
    toggle_was_down_ = inputs.toggle_key;
    if (panel && menu_.is_open()) mouse(inputs, *panel, width, height);
    if (!menu_.is_open()) break;
    if (panel && drawn != menu_.revision()) {
      panel->draw(menu_.view());
      ports_.show(panel->pixels(), panel->width(), panel->height());
      drawn = menu_.revision();
    }
    ports_.repaint();
    ports_.wait();
  }
  menu_.close();
  ports_.hide();
  if (window_there) ports_.repaint();  // the picture without the menu, before the game goes on
  if (unsaved_) {
    unsaved_ = false;
    if (!ports_.save(gt4::menu_changes::to_text(changes_))) std::fprintf(stderr, "[menu] the changes could not be saved; they hold for this session\n");
  }
  swallowed_ = swallowed_wheel_ = 0xFFFFu;  // what is down now must not act in the game
  ports_.held(false);
}

void Host::mouse(const Inputs &inputs, const Panel &panel, int window_width, int window_height) {
  const int x = inputs.mouse_x - (window_width - panel.width()) / 2, y = inputs.mouse_y - (window_height - panel.height()) / 2;
  const bool moved = mouse_x_ != -1 && (inputs.mouse_x != mouse_x_ || inputs.mouse_y != mouse_y_);
  mouse_x_ = inputs.mouse_x;
  mouse_y_ = inputs.mouse_y;
  const bool clicked = inputs.mouse_button && !mouse_was_down_;
  mouse_was_down_ = inputs.mouse_button;
  if (!moved && !clicked) return;
  const std::vector<Panel::ItemPlace> &places = panel.places();
  for (std::size_t row = 0; row < places.size(); ++row) {
    if (!places[row].row.contains(x, y)) continue;
    if (clicked)
      menu_.click(static_cast<int>(row), places[row].left_arrow.contains(x, y), places[row].right_arrow.contains(x, y));
    else
      menu_.point_at(static_cast<int>(row));
    return;
  }
}

}  // namespace gt4::overlay_menu
