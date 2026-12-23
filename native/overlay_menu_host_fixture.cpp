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
  gt4::live::Graphics graphics;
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
    controls.analog = gt4::controls::default_controls();
    controls.set_analog = [this](const std::string &id, const std::string &value) { event((id + "=" + value).c_str()); };
    controls.graphics = gt4::live::Graphics{};
    controls.set_graphics = [this](const gt4::live::Graphics &wanted) { graphics = wanted; event("graphics"); };
    controls.scales = parse_render_scales("50:2,75:3,100:4,125:5,150:6,175:7,200:8");
    controls.graphics->scale = 4;
    controls.has_textures = true;
    controls.frame_rate = 60;
    controls.set_frame_rate = [this](int rate) { event(rate == 30 ? "30" : "60"); };
    controls.force_strength = [] { return 1.0; };
    controls.set_force_strength = [](double) {};
    controls.language = [] { return Language::pt_br; };
    controls.set_language = [this](Language language) { host->menu().set_language(language); };
    controls.quit = [this] { event("quit"); frames_until_window_closes = frames; };
    return controls;
  }
  Game() { host = std::make_unique<Host>(game_rows(controls()), Language::pt_br, ports(), game_pages()); }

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
  int page = 0;
  for (const Row &row : game_rows(game.controls())) {
    if (row.page != page) keys = std::string(static_cast<std::size_t>(page = row.page), 'n');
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
    game.host = std::make_unique<Host>(game_rows(game.controls()), Language::en_us, game.ports(), game_pages());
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
  for (const char key : "p" + down_to("performance_hud").substr(1) + "rr.b") {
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
  check(steered.has("lstick_curve=quadratic") && steered.has("lstick_curve=cubic") && gt4::menu_changes::from_text(steered.saved).at("lstick_curve") == "cubic",
        "the steering response, at once and for the launcher");

  Game zone;
  zone.press((down_to("r2_deadzone") + "lb").c_str());
  zone.open();
  check(zone.has("r2_deadzone=11") && gt4::menu_changes::from_text(zone.saved).at("r2_deadzone") == "11", "a dead zone, one percent at a time");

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

// TASK-222: the graphics rows share one copy of the settings; the scale waits for the menu to close.
void test_graphics() {
  Game game;
  game.press((down_to("fxaa") + "a" + "d" + "rr" + "dd" + "a" + "b").c_str());  // anti-aliasing, sharpening twice, and the light flares off
  game.open();
  const gt4::menu_changes::Changes saved = gt4::menu_changes::from_text(game.saved);
  check(game.graphics.fxaa && game.graphics.sharpening == 2 && !game.graphics.flares && game.graphics.road_sheen && game.graphics.scale == 4, "each row changes its own part");
  check(saved == gt4::menu_changes::Changes{{"coregs_sharpening", "medium"}, {"effect_flares", "false"}, {"fxaa", "true"}}, "in the launcher's words");

  Game slower;
  slower.press((down_to("frame_rate") + "rb").c_str());
  slower.open();
  check(slower.has("30") && gt4::menu_changes::from_text(slower.saved).at("frame_rate") == "30", "30 FPS");

  // The scale: the work after the menu closed holds the game, says how far it is, and Back leaves it.
  for (const bool impatient : {false, true}) {
    Game scaled;
    int asked = 0;
    bool skipped = false, shown_progress = false;
    Ports ports = scaled.ports();
    ports.finish = [&]() -> std::optional<Ports::Work> {
      check(!scaled.host->menu().is_open(), "nothing is made ready while the menu is open");
      if (scaled.graphics.scale == 4) return std::nullopt;
      ++asked;
      if (skipped || asked > 200) return std::nullopt;
      return Ports::Work{asked / 2, asked < 4 ? 0 : 100};
    };
    ports.skip = [&] { skipped = true; };
    ports.show = [&](const Scene &scene) { shown_progress |= scene.places().empty() && !scene.shapes().empty(); };
    scaled.host = std::make_unique<Host>(game_rows(scaled.controls()), Language::en_us, ports, game_pages());
    scaled.press((down_to(kScaleRow) + "rrb").c_str());
    if (impatient) {
      Inputs back;
      back.keys[static_cast<std::size_t>(Key::back)] = true;
      scaled.inputs.insert(scaled.inputs.end(), 40, Inputs{});
      scaled.inputs.push_back(back);
      scaled.inputs.push_back({});
    }
    scaled.open();
    check(scaled.graphics.scale == 6 && gt4::menu_changes::from_text(scaled.saved).at("render_scale") == "150", "two steps up, saved as the launcher's percentage");
    check(shown_progress && skipped == impatient && (impatient ? asked < 100 : asked > 200), impatient ? "Back leaves the preparation" : "the game waits for the preparation");
    check(scaled.events.back() == "released", "and goes on");
  }
  // The picture of a card that has none of the launcher's steps, and a text that is no list.
  GameControls odd = Game().controls();
  odd.graphics->scale = 9;
  check(scale_choices(odd).back().multiplier == 9 && scale_choices(odd).back().percent == 0, "a scale that is no step is offered too");
  check(parse_render_scales("50:2,75:2,100:3,125:3").size() == 2 && parse_render_scales("50:2,75:2,100:3,125:3")[0].percent == 75, "the same scale once, by the step closest to 100");
  check(parse_render_scales("").empty() && parse_render_scales(nullptr).empty() && parse_render_scales("4").empty() && parse_render_scales("50:3,75:2").empty() &&
            parse_render_scales("100:13").empty(), "a text that is no list of scales");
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
  Menu same(game_rows(game.controls()), Language::pt_br, game_pages());
  same.open();
  scene.open();
  scene.draw(same.view(), Buttons::xbox, game.width, game.height, 1.0f / 60.0f);
  const Rect tab = scene.page_places()[1];
  same.press(Key::next_page);
  std::size_t row = 0;
  for (const View::Item &item : same.view().items) {
    if (item.id == "performance_hud") break;
    ++row;
  }
  scene.draw(same.view(), Buttons::xbox, game.width, game.height, 1.0f / 60.0f);
  const Rect place = scene.places()[row].row;
  check(down_to("performance_hud").size() == row + 1, "the rows are where the keys find them");
  Inputs away, over, click, on_tab, tab_click;
  on_tab.mouse_x = tab.left + 4;
  on_tab.mouse_y = (tab.top + tab.bottom) / 2;
  tab_click = on_tab;
  tab_click.mouse_button = true;
  gt4::overlay::performance_display_request().store(gt4::overlay::kFromStart);
  away.mouse_button = true;  // down since before the menu opened: not a click
  over.mouse_x = place.left + 4;
  over.mouse_y = (place.top + place.bottom) / 2;
  click = over;
  click.mouse_button = true;
  game.inputs = {away, on_tab, tab_click, on_tab, over, click, click, over};
  Inputs back;
  back.keys[static_cast<std::size_t>(Key::back)] = true;
  game.inputs.push_back(back);
  game.open();
  check(place.right > place.left, "the row is in sight");
  check(gt4::overlay::performance_display_request().load() == gt4::overlay::kHudFps, "a click on a page's name, then one click changes the row under the mouse once");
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
  add_wheel_keys((1u << 2) | (1u << 4), 5, inputs);  // Circle, R1, hat down-left
  check(inputs.keys == std::array<bool, KeyRepeat::kKeys>{false, true, true, false, false, true, false, true}, "the wheel's hat and buttons");
}

}  // namespace

int main() {
  gt4::fov_adjust::configure_from_environment();
  test_opening();
  test_function_key();
  test_changes();
  test_graphics();
  test_leaving();
  test_mouse();
  test_texts();
  if (failures == 0) std::puts("overlay menu host: all checks passed");
  return failures == 0 ? 0 : 1;
}
