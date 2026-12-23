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
                        kL1 = 1u << 10, kR1 = 1u << 11, kCircle = 1u << 13, kCross = 1u << 14;
// The Driving Force Pro's buttons (gt4::usb::DfpInput::buttons).
constexpr std::uint16_t kWheelCross = 1u << 0, kWheelCircle = 1u << 2, kWheelR1 = 1u << 4, kWheelL1 = 1u << 5, kWheelSelect = 1u << 8, kWheelStart = 1u << 9;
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
  key(inputs, Key::previous_page) |= held(kL1);
  key(inputs, Key::next_page) |= held(kR1);
}

void add_wheel_keys(std::uint16_t buttons, std::uint8_t hat, Inputs &inputs) {
  key(inputs, Key::up) |= hat == 7 || hat == 0 || hat == 1;  // clockwise from up in steps of 45 degrees, 8 at rest
  key(inputs, Key::right) |= hat >= 1 && hat <= 3;
  key(inputs, Key::down) |= hat >= 3 && hat <= 5;
  key(inputs, Key::left) |= hat >= 5 && hat <= 7;
  key(inputs, Key::accept) |= (buttons & kWheelCross) != 0;
  key(inputs, Key::back) |= (buttons & kWheelCircle) != 0;
  key(inputs, Key::previous_page) |= (buttons & kWheelL1) != 0;
  key(inputs, Key::next_page) |= (buttons & kWheelR1) != 0;
}

bool TestScript::parse(const char *text) {
  keys_.clear();
  frame_ = 0;
  if (text == nullptr) return false;
  char *end = nullptr;
  vblank_ = std::strtoull(text, &end, 10);
  if (end == text || *end != ':' || end[1] == '\0' || std::strspn(end + 1, "udlrabpn.") != std::strlen(end + 1)) return false;
  keys_ = end + 1;
  return true;
}

bool TestScript::next(Inputs &inputs) {
  const std::size_t step = frame_ / (2 * kStepFrames);
  if (step >= keys_.size()) return false;
  const bool down = frame_ % (2 * kStepFrames) >= kStepFrames;  // released first: a key down when the menu opens is ignored
  ++frame_;
  static constexpr char kLetters[] = "udlrabpn";
  if (const char *letter = std::strchr(kLetters, keys_[step]); down && letter != nullptr) inputs.keys[static_cast<std::size_t>(letter - kLetters)] = true;
  return true;
}

Host::Host(std::vector<Row> rows, Language language, Ports ports, std::vector<Text> pages)
    : menu_(std::move(rows), language, std::move(pages)), ports_(std::move(ports)) {}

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
  scene_.open();
  repeat_.reset();
  bool window_there = true;
  busy_.reset();
  float seconds = 1.0f / 60.0f;
  mouse_was_down_ = true;  // a button already down is not a click
  mouse_x_ = mouse_y_ = -1;
  while (!scene_.gone()) {
    if (!ports_.pump()) {
      window_there = false;
      break;
    }
    int width = 0, height = 0;
    ports_.window_size(width, height);
    const bool visible = width > 0 && height > 0;  // not minimised
    const Inputs inputs = ports_.read();
    if (menu_.is_open()) {
      if (inputs.buttons) buttons_ = *inputs.buttons;
      bool down[KeyRepeat::kKeys];
      for (int index = 0; index < KeyRepeat::kKeys; ++index) down[index] = inputs.keys[static_cast<std::size_t>(index)];
      for (const Key pressed : repeat_.update(down)) menu_.press(pressed);
      if (inputs.toggle_key && !toggle_was_down_) menu_.close();
      if (visible && menu_.is_open()) mouse(inputs);
    }
    if (!menu_.is_open()) finish_work(inputs);
    toggle_was_down_ = inputs.toggle_key;
    if (visible) {
      scene_.draw(busy_ ? *busy_ : menu_.view(), buttons_, width, height, seconds);
      ports_.show(scene_);
      ports_.repaint();
    } else if (!menu_.is_open() && scene_.closing()) {
      break;
    }
    seconds = ports_.wait();
  }
  menu_.close();
  scene_.close();
  ports_.hide();
  if (window_there) ports_.repaint();  // the picture without the menu, before the game goes on
  if (unsaved_) {
    unsaved_ = false;
    if (!ports_.save(gt4::menu_changes::to_text(changes_))) std::fprintf(stderr, "[menu] the changes could not be saved; they hold for this session\n");
  }
  swallowed_ = swallowed_wheel_ = 0xFFFFu;  // what is down now must not act in the game
  ports_.held(false);
}

// The menu is closed: the last work, then the picture goes out before the game goes on.
void Host::finish_work(const Inputs &inputs) {
  if (scene_.closing()) return;
  const std::optional<Ports::Work> work = ports_.finish ? ports_.finish() : std::nullopt;
  if (!work) {
    scene_.close();
    return;
  }
  if (work->total <= 0) return;
  if (!busy_) repeat_.reset();  // the Back that closed the menu does not skip
  busy_ = menu_.busy_view(work->done, work->total);
  bool down[KeyRepeat::kKeys];
  for (int index = 0; index < KeyRepeat::kKeys; ++index) down[index] = inputs.keys[static_cast<std::size_t>(index)];
  for (const Key pressed : repeat_.update(down))
    if (pressed == Key::back && ports_.skip) ports_.skip();
}

// The places are those of the last picture, which is what the player sees.
void Host::mouse(const Inputs &inputs) {
  const int x = inputs.mouse_x, y = inputs.mouse_y;
  const bool moved = mouse_x_ != -1 && (x != mouse_x_ || y != mouse_y_);
  mouse_x_ = x;
  mouse_y_ = y;
  const bool clicked = inputs.mouse_button && !mouse_was_down_;
  mouse_was_down_ = inputs.mouse_button;
  if (!moved && !clicked) return;
  if (menu_.asking()) {
    const bool yes = scene_.yes_place().contains(x, y);
    if (!yes && !scene_.no_place().contains(x, y)) return;
    if (clicked)
      menu_.answer(yes);
    else
      menu_.point_at_answer(yes);
    return;
  }
  const std::vector<Rect> &pages = scene_.page_places();
  for (std::size_t page = 0; page < pages.size(); ++page)
    if (clicked && pages[page].contains(x, y)) return menu_.show_page(static_cast<int>(page));
  const std::vector<Scene::ItemPlace> &places = scene_.places();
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
