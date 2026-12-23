// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the menu held over a game that is not there: every port is a fake, the menu, the scene and the rows are the real ones.
#include "camera_360.hpp"
#include "fov_adjust.hpp"
#include "overlay_menu_host.hpp"
#include "overlay_menu_rows.hpp"
#include "overlay_surface.hpp"
#include "trigger_range.hpp"

#include <cstdio>
#include <deque>
#include <string>
#include <vector>

namespace {
using namespace gt4::overlay_menu;
using gt4::pad::PadState;

int failures = 0;
void check(bool good, const char *what) {
  if (good) return;
  ++failures;
  std::fprintf(stderr, "FAILED: %s\n", what);
}

constexpr std::uint16_t kSelectStart = (1u << 0) | (1u << 3), kCross = 1u << 14;

PadState pad_with(std::uint16_t buttons) {
  PadState pad;
  pad.buttons = buttons;
  for (int bit = 0; bit < 16; ++bit)
    if (buttons & (1u << bit)) pad.pressures[static_cast<std::size_t>(bit)] = 255;
  return pad;
}

// A game: what the host asked for, in order, and the inputs it reads (the last one repeats).
struct Game {
  std::vector<std::string> events;
  std::deque<Inputs> inputs;
  std::string saved;
  int frames = 0, frames_until_window_closes = -1;
  int width = 1280, height = 720;
  bool may_open = true;
  std::unique_ptr<Host> host;

  void event(const char *name) {
    if (events.empty() || events.back() != name) events.emplace_back(name);
  }
  Ports ports() {
    Ports ports;
    ports.pump = [this] { return frames_until_window_closes != frames; };
    ports.read = [this] {
      ++frames;
      if (frames == 5000) check(false, "the menu closed by itself");
      if (frames >= 5000) host->menu().close();
      if (inputs.empty()) return Inputs{};
      const Inputs now = inputs.front();
      if (inputs.size() > 1) inputs.pop_front();
      return now;
    };
    ports.window_size = [this](int &w, int &h) { w = width; h = height; };
    ports.settle = [this] { event("settle"); };
    ports.show = [this](const Scene &scene) {
      check(scene.shapes().size() < gt4::overlay::kMaxShapes, "the shapes fit the renderer's buffer");
      if (events.back() != "repaint") event("show");
    };
    ports.hide = [this] { event("hide"); };
    ports.repaint = [this] { event("repaint"); };
    ports.wait = [] { return 1.0f / 60.0f; };
    ports.held = [this](bool held) { event(held ? "held" : "released"); };
    ports.may_open = [this] { return may_open; };
    ports.save = [this](const std::string &text) { saved = text; event("save"); return true; };
    return ports;
  }
  GameControls controls() {
    GameControls controls;
    controls.resume = [this] { host->menu().close(); };
    controls.remember = [this](const std::string &id, const std::string &value) { host->remember(id, value); };
    controls.fullscreen = [] { return false; };
    controls.set_fullscreen = [this](bool on) { event(on ? "fullscreen" : "windowed"); };
    controls.set_steering_curve = [this](gt4::controls::Curve curve) { event(gt4::controls::curve_name(curve)); };
    controls.force_strength = [] { return 1.0; };
    controls.set_force_strength = [](double) {};
    controls.language = [] { return Language::pt_br; };
    controls.set_language = [this](Language language) { host->menu().set_language(language); };
    controls.quit = [this] { event("quit"); frames_until_window_closes = frames; };
    return controls;
  }
  Game() { host = std::make_unique<Host>(game_rows(controls()), Language::pt_br, ports()); }

  void press(const char *keys) {
    TestScript script;
    check(script.parse((std::string("0:") + keys).c_str()), "the script is read");
    Inputs now;
    while (now = {}, script.next(now)) inputs.push_back(now);
    inputs.push_back({});
  }
  void open() {
    host->request_open();
    host->after_frame();
  }
  bool has(const char *name) const {
    for (const std::string &event : events)
      if (event == name) return true;
    return false;
  }
};

// How many times down is pressed to reach a row.
std::string down_to(const std::string &id) {
  Game game;
  std::string keys;
  for (const Row &row : game_rows(game.controls())) {
    if (row.id == id) return keys;
    keys += 'd';
  }
  check(false, ("the menu has " + id).c_str());
  return {};
}

void test_opening() {
  Game game;
  for (int vblank = 1; vblank < OpenGesture::kHoldVblanks; ++vblank) {
    const PadState seen = game.host->filter(pad_with(kSelectStart | kCross), 0, false);
    check(seen.buttons == kCross && seen.pressures[0] == 0 && seen.pressures[14] == 255, "Select and Start together are kept from the game");
    game.host->after_frame();
  }
  check(game.host->times_held() == 0, "not open before the hold is over");
  check(game.host->filter(pad_with(1u << 3), 0, false).buttons == 0, "Start alone, still held, stays hidden");
  game.host->filter({}, 0, false);
  check(game.host->filter(pad_with(1u << 3), 0, false).buttons == 1u << 3, "Start alone pauses the race as before");
  game.host->filter({}, 0, false);

  game.press("b");
  for (int vblank = 0; vblank < OpenGesture::kHoldVblanks; ++vblank) {
    game.host->filter({}, (1u << 8) | (1u << 9), false);
    check(game.host->hidden_wheel_buttons() == ((1u << 8) | (1u << 9)), "the wheel's Select and Start are hidden too");
  }
  game.host->after_frame();
  check(game.host->times_held() == 1, "the wheel opens the menu");
  check(game.events == std::vector<std::string>{"held", "settle", "show", "repaint", "hide", "repaint", "released"}, "the order of a held frame");
  check(game.saved.empty(), "nothing changed, nothing saved");

  check(game.host->filter(pad_with(kCross), 1u << 0, false).buttons == 0 && game.host->hidden_wheel_buttons() == 1, "a button still down does not act in the game");
  game.host->filter({}, 0, false);
  check(game.host->filter(pad_with(kCross), 1u << 0, false).buttons == kCross && game.host->hidden_wheel_buttons() == 0, "pressed again, it does");

  game.may_open = false;
  game.host->filter({}, 0, true);
  game.host->after_frame();
  check(game.host->times_held() == 1, "refused by the achievements");
  game.may_open = true;
  game.host->after_frame();
  check(game.host->times_held() == 1, "a refusal is not kept for later");
}

void test_function_key() {
  Game game;
  Inputs pressed, released;
  pressed.toggle_key = true;
  game.host->filter({}, 0, true);
  game.inputs = {pressed, pressed, pressed, released, released, pressed};  // and it stays down
  game.host->after_frame();
  check(game.frames >= 6 && game.frames < 30, "F1 closes the menu when pressed again, not while still down");
  game.host->filter({}, 0, true);
  game.host->after_frame();
  check(game.host->times_held() == 1, "the F1 that closed the menu does not open it again");
}

void test_changes() {
  const bool has_camera = gt4::camera360::active_addresses().complete();
  if (has_camera) {
    Game game;
    gt4::camera360::set_enabled(true);
    game.host = std::make_unique<Host>(game_rows(game.controls()), Language::en_us, game.ports());
    game.host->keep({{"performance_hud", "fps"}});
    game.press((down_to("camera_360") + "ab").c_str());
    game.open();
    check(!gt4::camera360::enabled(), "the 360 camera is off at once");
    const gt4::menu_changes::Changes saved = gt4::menu_changes::from_text(game.saved);
    check(saved == gt4::menu_changes::Changes{{"camera_360", "off"}, {"performance_hud", "fps"}}, "saved, with what an earlier session left");
    gt4::camera360::set_enabled(true);
  }
  Game spoken;
  spoken.press((down_to("language") + "lb").c_str());
  spoken.open();
  check(spoken.host->menu().language() == Language::en_us && gt4::menu_changes::from_text(spoken.saved).at("language") == "en-US", "the menu's language, at once and for the launcher");

  Game game;
  gt4::trigger_range::set_enabled(false);
  game.press((down_to("trigger_full_range") + "a").c_str());
  for (const char key : down_to("performance_hud").substr(down_to("trigger_full_range").size()) + "rr.b") {
    TestScript script;
    script.parse((std::string("0:") + key).c_str());
    Inputs now;
    while (now = {}, script.next(now)) game.inputs.push_back(now);
  }
  game.open();
  check(gt4::trigger_range::enabled() && gt4::controls::pressure_scale() == gt4::controls::PressureScale::full, "both sides of the full trigger range");
  check(gt4::overlay::performance_display_request().load() == gt4::overlay::kHudFull, "the performance display is asked for");
  check(gt4::menu_changes::from_text(game.saved).at("performance_hud") == "full", "the launcher's word for it");

  Game steered;
  steered.press((down_to(kSteeringRow) + "rrb").c_str());
  steered.open();
  check(steered.has("quadratic") && steered.has("cubic") && gt4::menu_changes::from_text(steered.saved).at("lstick_curve") == "cubic",
        "the steering response, at once and for the launcher");

  Game zoomed;
  zoomed.press((down_to(kZoomRow) + "rb").c_str());
  zoomed.open();
  check(zoom_percent() == 105 && gt4::menu_changes::from_text(zoomed.saved).at("camera_zoom") == "105", "the zoom is kept for the next time");

  for (int percent = 50; percent <= 200; percent += 5) {
    set_zoom_percent(percent);
    check(zoom_percent() == percent, "every zoom of the slider comes back as itself");
  }
  set_zoom_percent(100);
  check(gt4::fov_adjust::current_steps() == 0, "1.00x is the game's own camera");
}

void test_leaving() {
  Game game;
  game.press((down_to("quit") + "ala").c_str());  // the question starts on No
  game.open();
  check(game.has("quit") && game.events.back() == "released", "Quit asks and leaves");
  check(game.events[game.events.size() - 2] == "hide", "a window that is gone is not painted");

  Game resumed;
  resumed.press("a");
  resumed.open();
  check(resumed.events.back() == "released" && !resumed.has("quit"), "Resume is the first row");
}

void test_mouse() {
  Game game;
  Scene scene;
  Menu same(game_rows(game.controls()), Language::pt_br);
  same.open();
  scene.open();
  scene.draw(same.view(), Buttons::xbox, game.width, game.height, 1.0f / 60.0f);
  const std::size_t row = down_to("fullscreen").size();
  const Rect place = scene.places()[row].row;
  Inputs away, over, click;
  away.mouse_button = true;  // down since before the menu opened: not a click
  over.mouse_x = place.left + 4;
  over.mouse_y = (place.top + place.bottom) / 2;
  click = over;
  click.mouse_button = true;
  game.inputs = {away, over, click, click, over};
  Inputs back;
  back.keys[static_cast<std::size_t>(Key::back)] = true;
  game.inputs.push_back(back);
  game.open();
  check(place.right > place.left, "the row is in sight");
  check(game.has("fullscreen") && !game.has("windowed"), "one click changes the row under the mouse once");
}

void test_texts() {
  using gt4::menu_changes::Changes, gt4::menu_changes::from_text, gt4::menu_changes::to_text;
  const Changes changes{{"camera_360", "off"}, {"wheel_force", "120"}};
  check(from_text(to_text(changes)) == changes, "the changes file is read back");
  check(from_text("version = 2\n[changes]\na = \"b\"\n").empty() && from_text("[other]\na = \"b\"\nversion = 1\n").empty() && from_text("").empty(),
        "another version or section gives nothing");
  check(menu_language("pt-BR", false) == Language::pt_br && menu_language("en-US", true) == Language::en_us &&
            menu_language(nullptr, true) == Language::pt_br && menu_language("de", false) == Language::en_us, "the menu's language");
  TestScript script;
  check(!script.parse(nullptr) && !script.parse("") && !script.parse("12") && !script.parse("12:") && !script.parse("12:x") && !script.active(), "a wrong test is no test");
  check(script.parse("1200:da.b") && script.active() && script.vblank() == 1200, "a test is read");
  for (const Language language : {Language::en_us, Language::pt_br}) {
    Game game;
    for (const Row &row : game_rows(game.controls())) check(!row.label.in(language).empty() && !row.help.in(language).empty(), row.id.c_str());
  }
  Inputs inputs;
  add_wheel_keys(1u << 2, 5, inputs);  // Circle, hat down-left
  check(inputs.keys == std::array<bool, KeyRepeat::kKeys>{false, true, true, false, false, true}, "the wheel's hat and buttons");
}

}  // namespace

int main() {
  gt4::fov_adjust::configure_from_environment();
  test_opening();
  test_function_key();
  test_changes();
  test_leaving();
  test_mouse();
  test_texts();
  if (failures == 0) std::puts("overlay menu host: all checks passed");
  return failures == 0 ? 0 : 1;
}
