// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the menu's rules (rows, keys, questions, the shortcut, key repeat) and the panel's layout and pixels.
// With `--png <folder>` it also writes the pictures a person checks: 32-bit BMP files over a mid-grey background.
#include "overlay_menu.hpp"
#include "overlay_menu_panel.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace gt4::overlay_menu;

namespace {

int failures = 0;

void require(bool condition, const char *what) {
  std::printf("%s  %s\n", condition ? "PASS" : "FAIL", what);
  if (!condition) ++failures;
}

// What the rows did: the values they were given by apply() and how often their run() was called.
struct Log {
  std::vector<int> applied;
  int runs = 0;
};

Row make_toggle(const std::string &id, int value, Log &log) {
  Row row;
  row.id = id;
  row.kind = RowKind::toggle;
  row.label = Text{"Toggle " + id, "Alternar " + id};
  row.help = Text{"Help of the toggle.", "Ajuda do alternar."};
  row.value = value;
  row.apply = [&log](int v) { log.applied.push_back(v); };
  return row;
}

Row make_choice(const std::string &id, const std::vector<std::string> &names, int value, Log &log) {
  Row row;
  row.id = id;
  row.kind = RowKind::choice;
  row.label = Text{"Choice " + id, "Escolha " + id};
  row.help = Text{"Help of the choice.", "Ajuda da escolha."};
  for (const std::string &name : names) row.values.push_back(Text{name, name});
  row.value = value;
  row.apply = [&log](int v) { log.applied.push_back(v); };
  return row;
}

Row make_slider(const std::string &id, int minimum, int maximum, int step, int value, Log &log) {
  Row row;
  row.id = id;
  row.kind = RowKind::slider;
  row.label = Text{"Slider " + id, "Controle " + id};
  row.help = Text{"Help of the slider.", "Ajuda do controle."};
  row.minimum = minimum;
  row.maximum = maximum;
  row.step = step;
  row.value = value;
  row.value_text = [](int v) { return std::to_string(v) + "%"; };
  row.apply = [&log](int v) { log.applied.push_back(v); };
  return row;
}

Row make_action(const std::string &id, Log &log, bool with_question) {
  Row row;
  row.id = id;
  row.kind = RowKind::action;
  row.label = Text{"Action " + id, "Acao " + id};
  row.help = Text{"Help of the action.", "Ajuda da acao."};
  row.run = [&log] { ++log.runs; };
  if (with_question) row.question = Text{"Really " + id + "?", "Confirmar " + id + "?"};
  return row;
}

template <typename Function>
bool throws_invalid(Function function) {
  try {
    function();
  } catch (const std::invalid_argument &) {
    return true;
  }
  return false;
}

// Rows for the menu's own rules: a toggle, a three-value choice, a slider, an action and an action with a question.
std::vector<Row> rules_rows(Log &log) {
  std::vector<Row> rows;
  rows.push_back(make_toggle("t", 0, log));
  rows.push_back(make_choice("c", {"A", "B", "C"}, 0, log));
  rows.push_back(make_slider("s", 0, 10, 3, 9, log));
  rows.push_back(make_action("run", log, false));
  rows.push_back(make_action("quit", log, true));
  return rows;
}

void menu_construction() {
  Log log;
  require(throws_invalid([] { Menu(std::vector<Row>{}, Language::en_us); }), "menu: no rows is refused");
  require(throws_invalid([&log] {
            Row row = make_toggle("", 0, log);
            Menu(std::vector<Row>{row}, Language::en_us);
          }),
          "menu: a row without an id is refused");
  require(throws_invalid([&log] {
            Row row = make_choice("c", {}, 0, log);
            Menu(std::vector<Row>{row}, Language::en_us);
          }),
          "menu: a choice without values is refused");
  require(throws_invalid([&log] {
            Row row = make_choice("c", {"A", "B"}, 2, log);
            Menu(std::vector<Row>{row}, Language::en_us);
          }),
          "menu: a choice value out of range is refused");
  require(throws_invalid([&log] {
            Row row = make_toggle("t", 2, log);
            Menu(std::vector<Row>{row}, Language::en_us);
          }),
          "menu: a toggle value other than 0 or 1 is refused");
  require(throws_invalid([&log] {
            Row row = make_slider("s", 0, 10, 0, 5, log);
            Menu(std::vector<Row>{row}, Language::en_us);
          }),
          "menu: a slider step that is not positive is refused");
  require(throws_invalid([&log] {
            Row row = make_slider("s", 10, 0, 1, 5, log);
            Menu(std::vector<Row>{row}, Language::en_us);
          }),
          "menu: a slider with minimum above maximum is refused");
  require(throws_invalid([&log] {
            Row row = make_slider("s", 0, 10, 1, 11, log);
            Menu(std::vector<Row>{row}, Language::en_us);
          }),
          "menu: a slider value out of range is refused");
  require(throws_invalid([&log] {
            Row row = make_action("a", log, false);
            row.run = nullptr;
            Menu(std::vector<Row>{row}, Language::en_us);
          }),
          "menu: an action without run is refused");
  Menu ok(rules_rows(log), Language::en_us);
  require(!ok.is_open(), "menu: starts closed");
}

void menu_texts() {
  Log log;
  Menu english(rules_rows(log), Language::en_us);
  english.open();
  View en = english.view();
  require(en.title == "GT4Recomp", "menu: title is GT4Recomp");
  require(en.hints == "D-pad choose    A change    B back", "menu: English hints");
  require(en.help == "Help of the toggle.", "menu: help of the selected row");
  require(en.items[0].value == "Off", "menu: a toggle without names shows Off");

  Menu portuguese(rules_rows(log), Language::pt_br);
  portuguese.open();
  portuguese.press(Key::accept);
  View pt = portuguese.view();
  require(pt.hints == "Direcional escolhe    A muda    B volta", "menu: Portuguese hints");
  require(pt.items[0].value == "Ligado", "menu: a toggle without names shows Ligado in pt-BR");
  require(pt.help == "Ajuda do alternar.", "menu: Portuguese help");
}

void menu_selection_wraps() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.open();
  require(menu.view().items[0].selected, "menu: open selects the first row");
  menu.press(Key::up);
  require(menu.view().items[4].selected, "menu: up from the first row wraps to the last");
  menu.press(Key::down);
  require(menu.view().items[0].selected, "menu: down from the last row wraps to the first");
  for (int i = 0; i < 5; ++i) menu.press(Key::down);
  require(menu.view().items[0].selected, "menu: down through all rows comes back to the first");
}

void menu_toggle_rules() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.open();
  menu.press(Key::accept);
  require(log.applied == std::vector<int>{1}, "toggle: accept turns it on, apply once with 1");
  require(menu.view().items[0].on, "toggle: the view shows it on");
  menu.press(Key::accept);
  menu.press(Key::left);
  menu.press(Key::right);
  require(log.applied == std::vector<int>({1, 0, 1, 0}), "toggle: accept, left and right each flip it once");
}

void menu_choice_rules() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.open();
  menu.press(Key::down);
  menu.press(Key::left);
  require(log.applied.empty(), "choice: left at the first value does nothing");
  menu.press(Key::right);
  menu.press(Key::right);
  menu.press(Key::right);
  require(log.applied == std::vector<int>({1, 2}), "choice: right steps and stops at the last value");
  menu.press(Key::accept);
  require(log.applied == std::vector<int>({1, 2, 0}), "choice: accept wraps from the last value to the first");
  menu.press(Key::accept);
  require(log.applied == std::vector<int>({1, 2, 0, 1}), "choice: accept steps on");
  require(menu.view().items[1].value == "B", "choice: the view shows the value's name");
}

void menu_slider_rules() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.open();
  menu.press(Key::down);
  menu.press(Key::down);
  menu.press(Key::right);
  require(log.applied == std::vector<int>{10}, "slider: right from 9 with step 3 stops at the maximum 10");
  menu.press(Key::right);
  require(log.applied == std::vector<int>{10}, "slider: right at the maximum does nothing");
  menu.press(Key::left);
  menu.press(Key::left);
  menu.press(Key::left);
  menu.press(Key::left);
  require(log.applied == std::vector<int>({10, 7, 4, 1, 0}), "slider: left steps by 3 and stops at the minimum");
  menu.press(Key::left);
  require(log.applied.size() == 5, "slider: left at the minimum does nothing");
  menu.press(Key::accept);
  require(log.applied.size() == 5, "slider: accept does nothing");
  const View view = menu.view();
  require(view.items[2].value == "0%", "slider: the value text comes from value_text");
  require(!view.items[2].can_go_left && view.items[2].can_go_right, "slider: at the minimum only right can go");
  require(view.items[2].fraction == 0.0, "slider: fraction is 0 at the minimum");
}

void menu_actions() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.open();
  menu.press(Key::down);
  menu.press(Key::down);
  menu.press(Key::down);
  menu.press(Key::left);
  menu.press(Key::right);
  require(log.runs == 0, "action: left and right do not run it");
  menu.press(Key::accept);
  menu.press(Key::accept);
  require(log.runs == 2 && menu.is_open(), "action: accept runs it each time and the menu stays open");
}

void menu_question_rules() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.open();
  for (int i = 0; i < 4; ++i) menu.press(Key::down);
  menu.press(Key::accept);
  require(menu.view().question.has_value(), "question: accept on an action with a question asks first");
  require(!menu.view().question->yes_selected && menu.view().question->no == "No", "question: No is selected at first");
  require(menu.view().question->yes == "Yes" && menu.view().question->text == "Really quit?", "question: English texts");
  require(log.runs == 0, "question: nothing runs while asked");

  menu.press(Key::right);
  require(menu.view().question->yes_selected, "question: right selects Yes");
  menu.press(Key::up);
  require(!menu.view().question->yes_selected, "question: up switches back to No");
  menu.press(Key::accept);
  require(!menu.view().question.has_value() && log.runs == 0 && menu.is_open(), "question: accept on No closes only the question");

  menu.press(Key::accept);
  menu.press(Key::left);
  menu.press(Key::accept);
  require(log.runs == 1 && !menu.view().question.has_value() && menu.is_open(), "question: accept on Yes runs the action once");

  menu.press(Key::accept);
  menu.press(Key::back);
  require(!menu.view().question.has_value() && log.runs == 1 && menu.is_open(), "question: back closes only the question");
  menu.press(Key::back);
  require(!menu.is_open(), "menu: back closes the menu when no question is asked");
}

void menu_open_close() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.press(Key::accept);
  require(log.applied.empty() && !menu.is_open(), "menu: keys are ignored while closed");
  menu.open();
  menu.press(Key::down);
  menu.press(Key::down);
  menu.close();
  menu.open();
  require(menu.view().items[0].selected && !menu.view().question.has_value(), "menu: open selects the first row and no question");
}

void menu_mouse() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.click(0, false, false);
  require(!menu.is_open() && log.applied.empty(), "mouse: clicks are ignored while closed");
  menu.open();
  menu.point_at(2);
  require(menu.view().items[2].selected, "mouse: point_at selects the row");
  menu.point_at(9);
  require(menu.view().items[2].selected, "mouse: point_at out of range is ignored");
  menu.click(0, false, false);
  require(log.applied == std::vector<int>{1} && menu.view().items[0].selected, "mouse: click selects the row and accepts it");
  menu.click(1, false, true);   // right arrow: 0 -> 1
  menu.click(1, true, false);   // left arrow: 1 -> 0
  menu.click(1, false, false);  // the middle: accept steps on, 0 -> 1
  require(log.applied == std::vector<int>({1, 1, 0, 1}), "mouse: a choice's right arrow, left arrow and middle click step it");
  require(menu.view().items[1].selected, "mouse: the clicked row is the selected one");
  menu.click(-1, false, false);
  menu.click(5, false, false);
  require(menu.view().items[1].selected && log.applied.size() == 4, "mouse: click out of range is ignored");
  menu.point_at(4);
  menu.press(Key::accept);  // the quit action asks first
  menu.point_at(0);
  require(menu.view().question.has_value() && !menu.view().items[0].selected, "mouse: point_at is ignored while a question is asked");
  menu.click(0, false, false);
  require(menu.view().question.has_value() && log.applied.size() == 4, "mouse: clicks are ignored while a question is asked");
}

void menu_set_value() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.open();
  const std::uint64_t before = menu.revision();
  menu.set_value("t", 1);
  require(menu.view().items[0].on && log.applied.empty(), "set_value: shown on the toggle, not applied");
  require(menu.revision() != before, "set_value: a change moves the revision");
  menu.set_value("nope", 1);
  menu.set_value("t", 5);
  menu.set_value("quit", 1);
  require(log.applied.empty() && menu.view().items[0].on, "set_value: unknown ids, invalid values and actions are ignored");
  menu.set_value("c", 2);
  require(menu.view().items[1].value == "C" && log.applied.empty(), "set_value: a choice shows the new name, not applied");
  menu.press(Key::down);
  menu.press(Key::accept);
  require(log.applied == std::vector<int>{0}, "set_value: the next change starts from the shown value");
}

void menu_languages() {
  Log log;
  Menu menu(rules_rows(log), Language::pt_br);
  menu.open();
  menu.press(Key::down);
  menu.press(Key::down);
  menu.press(Key::down);
  menu.press(Key::down);
  menu.press(Key::accept);
  const View view = menu.view();
  require(view.question->text == "Confirmar quit?" && view.question->yes == "Sim" && view.question->no == "Não",
          "language: pt-BR question with Sim and Não");
  require(view.items[4].label == "Acao quit", "language: pt-BR label");
}

void menu_revision() {
  Log log;
  Menu menu(rules_rows(log), Language::en_us);
  menu.open();
  menu.point_at(1);  // a choice at its first value: left changes nothing
  const std::uint64_t opened = menu.revision();
  menu.press(Key::left);
  require(menu.revision() == opened, "revision: a press that changes nothing keeps the revision");
  menu.press(Key::accept);
  require(menu.revision() != opened, "revision: a change moves the revision");
}

void gesture_rules() {
  OpenGesture gesture;
  int opens = 0;
  bool hidden_all = true;
  for (int i = 0; i < OpenGesture::kHoldVblanks - 1; ++i) {
    const OpenGesture::Result r = gesture.update(true, true);
    opens += r.open ? 1 : 0;
    hidden_all = hidden_all && r.hide_from_game;
  }
  require(opens == 0 && hidden_all, "gesture: the game is held from the first update, and no open before the hold");
  const OpenGesture::Result at_hold = gesture.update(true, true);
  require(at_hold.open && at_hold.hide_from_game, "gesture: the menu opens when the hold reaches the count");
  for (int i = 0; i < 40; ++i) opens += gesture.update(true, true).open ? 1 : 0;
  require(opens == 0, "gesture: it opens once per hold");
  const OpenGesture::Result released = gesture.update(false, false);
  require(!released.hide_from_game && !released.open, "gesture: the game gets the buttons back when both are released");

  OpenGesture early;
  for (int i = 0; i < 30; ++i) early.update(true, true);
  const OpenGesture::Result one_left = early.update(true, false);
  require(one_left.hide_from_game && !one_left.open, "gesture: an early release keeps the game held while one button is down");
  require(!early.update(false, false).hide_from_game, "gesture: the hold ends when both are released");
  int early_opens = 0;
  for (int i = 0; i < OpenGesture::kHoldVblanks; ++i) early_opens += early.update(true, true).open ? 1 : 0;
  require(early_opens == 1, "gesture: after an early release the count starts again");

  OpenGesture partial;
  bool partial_hidden = false;
  int partial_opens = 0;
  for (int i = 0; i < 2 * OpenGesture::kHoldVblanks; ++i) {
    const OpenGesture::Result r = partial.update(true, false);
    partial_hidden = partial_hidden || r.hide_from_game;
    partial_opens += r.open ? 1 : 0;
  }
  require(!partial_hidden && partial_opens == 0, "gesture: one button alone neither hides nor opens");

  OpenGesture release_order;
  release_order.update(true, true);
  release_order.update(true, true);
  require(release_order.update(false, true).hide_from_game, "gesture: releasing Select keeps the game held while Start is down");
  require(!release_order.update(false, false).hide_from_game, "gesture: the game is free once both are released");
}

void key_repeat_rules() {
  KeyRepeat repeat;
  bool down[KeyRepeat::kKeys] = {};
  down[static_cast<int>(Key::up)] = true;
  std::vector<int> times;
  for (int t = 0; t <= 40; ++t) {
    for (const Key key : repeat.update(down)) {
      if (key == Key::up) times.push_back(t);
    }
  }
  require(times == std::vector<int>({0, 24, 29, 34, 39}), "key repeat: one press, then after the delay one every 5 updates");

  KeyRepeat accept_only;
  bool accept_down[KeyRepeat::kKeys] = {};
  accept_down[static_cast<int>(Key::accept)] = true;
  int accepts = 0;
  for (int t = 0; t < 100; ++t) {
    for (const Key key : accept_only.update(accept_down)) accepts += key == Key::accept ? 1 : 0;
  }
  require(accepts == 1, "key repeat: accept is pressed once and never repeats");

  KeyRepeat after_reset;
  bool held[KeyRepeat::kKeys] = {};
  held[static_cast<int>(Key::left)] = true;
  after_reset.reset();
  int presses_while_held = 0;
  for (int t = 0; t < 60; ++t) presses_while_held += static_cast<int>(after_reset.update(held).size());
  require(presses_while_held == 0, "key repeat: a key already down at reset gives nothing");
  bool released[KeyRepeat::kKeys] = {};
  after_reset.update(released);
  held[static_cast<int>(Key::left)] = true;
  const std::vector<Key> fresh = after_reset.update(held);
  require(fresh == std::vector<Key>{Key::left}, "key repeat: after the key is released, a new press acts");

  KeyRepeat several;
  bool two[KeyRepeat::kKeys] = {};
  two[static_cast<int>(Key::accept)] = true;
  two[static_cast<int>(Key::left)] = true;
  const std::vector<Key> both = several.update(two);
  require(both == std::vector<Key>({Key::left, Key::accept}), "key repeat: keys pressed together come in Key order");
}

// A view with the kinds of rows the panel draws, for the panel's own checks.
View sample_view(int selected) {
  View view;
  view.title = "GT4Recomp";
  view.hints = "D-pad choose    A change    B back";
  view.help = "A help text long enough to wrap over more than one line in the panel, so that the wrapping is part of the check.";
  const auto make = [selected](int index, const char *label, RowKind kind, const char *value) {
    View::Item item;
    item.label = label;
    item.kind = kind;
    item.value = value;
    item.selected = index == selected;
    item.can_go_left = true;
    item.can_go_right = true;
    item.fraction = 0.4;
    item.on = true;
    return item;
  };
  view.items.push_back(make(0, "Resume", RowKind::action, ""));
  view.items.push_back(make(1, "Right stick: 360 camera", RowKind::toggle, "On"));
  view.items.push_back(make(2, "Camera zoom", RowKind::slider, "1.00x"));
  view.items.push_back(make(3, "Performance display", RowKind::choice, "FPS"));
  view.items.push_back(make(4, "Fullscreen", RowKind::toggle, "Off"));
  view.items.push_back(make(5, "Quit game", RowKind::action, ""));
  return view;
}

// A panel drawn from `view`. A Panel cannot be copied, so it is handed out on the heap.
std::unique_ptr<Panel> drawn(int width, int height, const View &view) {
  auto panel = std::make_unique<Panel>(width, height);
  panel->draw(view);
  return panel;
}

bool same_pixels(const Panel &a, const Panel &b) {
  return a.width() == b.width() && a.height() == b.height() && a.pixels() == b.pixels();
}

bool inside(const Rect &r, int width, int height) {
  return r.left >= 0 && r.top >= 0 && r.right <= width && r.bottom <= height && r.left < r.right && r.top < r.bottom;
}

bool overlaps(const Rect &a, const Rect &b) {
  return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

bool empty(const Rect &r) {
  return r.left >= r.right || r.top >= r.bottom;
}

bool premultiplied(const Panel &panel) {
  for (const std::uint32_t pixel : panel.pixels()) {
    const std::uint32_t alpha = pixel >> 24;
    if ((pixel & 0xFFu) > alpha || ((pixel >> 8) & 0xFFu) > alpha || ((pixel >> 16) & 0xFFu) > alpha) return false;
  }
  return true;
}

std::uint32_t pixel_at(const Panel &panel, int x, int y) {
  return panel.pixels()[static_cast<std::size_t>(y) * static_cast<std::size_t>(panel.width()) + static_cast<std::size_t>(x)];
}

void panel_sizes() {
  const int sizes[][2] = {{640, 360}, {1280, 720}, {1920, 1080}, {3440, 1440}, {3840, 2160}};
  for (const auto &size : sizes) {
    const int window_w = size[0], window_h = size[1];
    const auto owner = drawn(window_w, window_h, sample_view(0));
    const Panel &panel = *owner;
    std::printf("INFO  %dx%d: panel %dx%d\n", window_w, window_h, panel.width(), panel.height());
    const std::string label = std::to_string(window_w) + "x" + std::to_string(window_h);
    require(panel.width() <= 0.44 * window_w + 1.0, ("panel: at most 44% of the width at " + label).c_str());
    require(panel.width() <= 0.62 * window_h * 16.0 / 9.0 + 1.0, ("panel: at most 62% of the height in 16:9 at " + label).c_str());
    require(panel.height() <= 0.86 * window_h + 0.5, ("panel: at most 86% of the height at " + label).c_str());
    require(panel.width() >= 64 && panel.height() > 0, ("panel: has a size at " + label).c_str());
    require(static_cast<std::size_t>(panel.width()) * static_cast<std::size_t>(panel.height()) == panel.pixels().size(),
            ("panel: pixels are width times height at " + label).c_str());
    require(!empty(Rect{0, 0, panel.width(), panel.height()}) && pixel_at(panel, 0, 0) >> 24 == 0,
            ("panel: corners are transparent at " + label).c_str());
    require(pixel_at(panel, panel.width() / 2, panel.height() / 2) >> 24 >= 200,  // 88% opaque body
            ("panel: the middle is mostly opaque at " + label).c_str());
    require(premultiplied(panel), ("panel: every pixel is premultiplied at " + label).c_str());
  }
}

void panel_selection_keeps_size() {
  const auto first_owner = drawn(1920, 1080, sample_view(0));
  const auto last_owner = drawn(1920, 1080, sample_view(5));
  const Panel &first = *first_owner;
  const Panel &last = *last_owner;
  require(first.width() == last.width() && first.height() == last.height(), "panel: the size does not change with the selection");
  require(!same_pixels(first, last), "panel: the selection changes the picture");
}

void panel_places() {
  const int sizes[][2] = {{640, 360}, {1280, 720}, {1920, 1080}, {3440, 1440}, {3840, 2160}};
  for (const auto &size : sizes) {
    Panel panel(size[0], size[1]);
    panel.draw(sample_view(3));
    const std::vector<Panel::ItemPlace> &places = panel.places();
    const std::string label = std::to_string(size[0]) + "x" + std::to_string(size[1]);
    bool rows_inside = places.size() == 6;
    bool arrows_inside = true;
    bool rows_apart = true;
    for (std::size_t i = 0; i < places.size(); ++i) {
      if (empty(places[i].row)) continue;
      rows_inside = rows_inside && inside(places[i].row, panel.width(), panel.height());
      for (const Rect *arrow : {&places[i].left_arrow, &places[i].right_arrow}) {
        if (empty(*arrow)) continue;
        arrows_inside = arrows_inside && inside(*arrow, panel.width(), panel.height()) && arrow->left >= places[i].row.left &&
                        arrow->right <= places[i].row.right && arrow->top >= places[i].row.top && arrow->bottom <= places[i].row.bottom;
      }
      if (!empty(places[i].left_arrow) && !empty(places[i].right_arrow)) {
        arrows_inside = arrows_inside && !overlaps(places[i].left_arrow, places[i].right_arrow);
      }
      for (std::size_t j = i + 1; j < places.size(); ++j) {
        rows_apart = rows_apart && !overlaps(places[i].row, places[j].row);
      }
    }
    require(rows_inside, ("places: every row inside the panel at " + label).c_str());
    require(arrows_inside, ("places: arrows inside their row and apart at " + label).c_str());
    require(rows_apart, ("places: rows do not overlap at " + label).c_str());
  }
}

void panel_scrolls() {
  View view;
  view.title = "GT4Recomp";
  view.hints = "hints";
  for (int i = 0; i < 20; ++i) {
    View::Item item;
    item.label = "Item " + std::to_string(i + 1);
    item.kind = RowKind::action;
    view.items.push_back(item);
  }
  view.items[19].selected = true;
  Panel bottom(1920, 1080);
  bottom.draw(view);
  int shown = 0;
  for (const Panel::ItemPlace &place : bottom.places()) shown += empty(place.row) ? 0 : 1;
  require(shown >= 1 && shown < 20, "scroll: only the rows that fit are drawn");
  require(!empty(bottom.places()[19].row) && empty(bottom.places()[0].row), "scroll: the selected last row is visible, the first is not");

  view.items[19].selected = false;
  view.items[0].selected = true;
  Panel top(1920, 1080);
  top.draw(view);
  require(!empty(top.places()[0].row) && empty(top.places()[19].row), "scroll: back to the top shows the first row");
  require(!same_pixels(top, bottom), "scroll: the scroll changes the picture");
}

void panel_accents() {
  View with_accent = sample_view(0);
  with_accent.items[1].label = "Não";
  View without_accent = sample_view(0);
  without_accent.items[1].label = "Nao";
  require(!same_pixels(*drawn(1920, 1080, with_accent), *drawn(1920, 1080, without_accent)),
          "accents: Não and Nao are drawn differently");

  View question = sample_view(0);
  question.question = View::Question{"Sair do jogo agora?", "Sim", "Não", false};
  View question_plain = question;
  question_plain.question->no = "Nao";
  require(!same_pixels(*drawn(1920, 1080, question), *drawn(1920, 1080, question_plain)), "accents: Não on the question buttons");
}

void panel_long_label_stops_before_value() {
  // A long label must not paint over the value zone: the zone's pixels are the same with or without the label.
  View long_label = sample_view(3);
  long_label.items[3].label = std::string(300, 'W') + " the label that never ends";
  View no_label = sample_view(3);
  no_label.items[3].label = "";
  Panel with_long(1920, 1080);
  with_long.draw(long_label);
  Panel without(1920, 1080);
  without.draw(no_label);
  const Panel::ItemPlace place = with_long.places()[3];
  const Rect zone{place.left_arrow.left, place.row.top, place.right_arrow.right, place.row.bottom};
  bool same_zone = true;
  for (int y = zone.top; y < zone.bottom; ++y) {
    for (int x = zone.left; x < zone.right; ++x) {
      same_zone = same_zone && pixel_at(with_long, x, y) == pixel_at(without, x, y);
    }
  }
  require(same_zone, "labels: a long label ends before the value zone");
}

void panel_arrows_dim() {
  View open = sample_view(3);
  View closed = sample_view(3);
  closed.items[3].can_go_left = false;
  require(!same_pixels(*drawn(1920, 1080, open), *drawn(1920, 1080, closed)), "arrows: a dimmed arrow is drawn differently");
}

void panel_question() {
  View plain = sample_view(5);
  View asked = sample_view(5);
  asked.question = View::Question{"Quit the game now?", "Yes", "No", false};
  const auto shown_owner = drawn(1920, 1080, asked);
  const Panel &shown = *shown_owner;
  require(!same_pixels(*drawn(1920, 1080, plain), shown), "question: the question changes the picture");
  require(premultiplied(shown), "question: the dimmed picture stays premultiplied");
  require(pixel_at(shown, shown.width() / 2, shown.height() / 2) >> 24 >= 240, "question: the centre box is still opaque");
}

void panel_odd_input() {
  bool threw = false;
  try {
    Panel empty_panel(1280, 720);
    empty_panel.draw(View{});
    require(empty_panel.places().empty(), "odd input: a view with no rows draws without places");
    require(premultiplied(empty_panel), "odd input: a view with no rows stays premultiplied");

    View odd;
    odd.title = "";
    odd.hints = "";
    odd.help = std::string(3000, 'x') + " " + std::string(200, 'y');
    View::Item empty_item;
    empty_item.label = "";
    empty_item.value = "";
    empty_item.kind = RowKind::choice;
    empty_item.selected = true;
    empty_item.can_go_left = true;
    View::Item broken;
    broken.label = std::string("\xFF\xFE broken utf-8 \xC3");
    broken.value = std::string(400, 'Z');
    broken.kind = RowKind::slider;
    broken.selected = true;
    broken.fraction = 7.5;
    View::Item toggle;
    toggle.label = std::string(200, 'L');
    toggle.kind = RowKind::toggle;
    toggle.value = "";
    toggle.on = true;
    odd.items = {empty_item, broken, toggle};
    odd.question = View::Question{"", "", "", true};
    Panel odd_panel(640, 360);
    odd_panel.draw(odd);
    require(premultiplied(odd_panel), "odd input: empty, huge and broken texts stay premultiplied");
    require(odd_panel.places().size() == 3, "odd input: one place per item");

    View many;
    many.items.resize(40);
    for (View::Item &item : many.items) {
      item.kind = RowKind::action;
      item.label = "row";
    }
    many.items[39].selected = true;
    Panel scroll_panel(3840, 2160);
    scroll_panel.draw(many);
    require(!empty(scroll_panel.places()[39].row), "odd input: forty rows scroll to the selected one");
  } catch (const std::exception &error) {
    std::printf("INFO  odd input threw: %s\n", error.what());
    threw = true;
  }
  require(!threw, "odd input: draw() does not throw");
}

// Writes a 32-bit BMP, composited over mid grey, so the panel's transparent corners show.
bool write_bmp(const std::filesystem::path &path, const Panel &panel) {
  const int width = panel.width(), height = panel.height();
  const std::size_t data_size = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
  std::vector<std::uint8_t> file(54u + data_size, 0);
  const auto put32 = [&file](std::size_t at, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) file[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (8 * i));
  };
  file[0] = 'B';
  file[1] = 'M';
  put32(2, static_cast<std::uint32_t>(file.size()));
  put32(10, 54);
  put32(14, 40);
  put32(18, static_cast<std::uint32_t>(width));
  put32(22, static_cast<std::uint32_t>(-height));  // top-down
  file[26] = 1;
  file[28] = 32;
  put32(34, static_cast<std::uint32_t>(data_size));
  constexpr int kGrey = 128;
  std::size_t out = 54;
  for (const std::uint32_t pixel : panel.pixels()) {
    const int alpha = static_cast<int>(pixel >> 24);
    const int red = static_cast<int>(pixel & 0xFFu) + kGrey * (255 - alpha) / 255;
    const int green = static_cast<int>((pixel >> 8) & 0xFFu) + kGrey * (255 - alpha) / 255;
    const int blue = static_cast<int>((pixel >> 16) & 0xFFu) + kGrey * (255 - alpha) / 255;
    file[out++] = static_cast<std::uint8_t>(blue);
    file[out++] = static_cast<std::uint8_t>(green);
    file[out++] = static_cast<std::uint8_t>(red);
    file[out++] = 255;
  }
  std::ofstream stream(path, std::ios::binary);
  if (!stream) return false;
  stream.write(reinterpret_cast<const char *>(file.data()), static_cast<std::streamsize>(file.size()));
  return static_cast<bool>(stream);
}

// The first rows of docs/tasks/RC18-OVERLAY-MENU.md. Every text has both languages; `language` only picks the decimal mark.
std::vector<Row> realistic_rows(Language language, Log &log) {
  const bool pt = language == Language::pt_br;
  std::vector<Row> rows;

  Row resume;
  resume.id = "resume";
  resume.kind = RowKind::action;
  resume.label = Text{"Resume", "Continuar"};
  resume.help = Text{"Closes this menu and returns to the race.", "Fecha este menu e volta à corrida."};
  resume.run = [&log] { ++log.runs; };
  rows.push_back(resume);

  Row camera = make_toggle("camera_360", 0, log);
  camera.label = Text{"Right stick: 360 camera", "Direito: câmera 360"};
  camera.help = Text{"The right stick swings the chase camera all the way around the car.",
                     "O direcional direito gira a câmera de perseguição em volta do carro."};
  rows.push_back(camera);

  Row zoom = make_slider("camera_zoom", 50, 200, 5, 100, log);
  zoom.label = Text{"Camera zoom", "Zoom da câmera"};
  zoom.help = Text{"Brings the chase camera closer or farther, for this session only.",
                   "Aproxima ou afasta a câmera de perseguição, só nesta sessão."};
  zoom.value_text = [pt](int v) {
    const std::string whole = std::to_string(v / 100);
    const std::string hundredths = v % 100 < 10 ? "0" + std::to_string(v % 100) : std::to_string(v % 100);
    return whole + (pt ? "," : ".") + hundredths + "x";
  };
  rows.push_back(zoom);

  Row trigger = make_toggle("trigger_full_range", 0, log);
  trigger.label = Text{"Full trigger range", "Curso total dos gatilhos"};
  trigger.help = Text{"Uses the full travel of L2 and R2 for throttle and brake.",
                      "Usa todo o curso de L2 e R2 para acelerador e freio."};
  rows.push_back(trigger);

  Row force = make_slider("wheel_ffb", 0, 200, 10, 100, log);
  force.label = Text{"Force feedback strength (with a wheel)", "Força do force feedback (com volante)"};
  force.help = Text{"Strength of the wheel's force feedback. Works only with a racing wheel.",
                    "Força do retorno de força do volante. Só funciona com volante."};
  force.value_text = [](int v) { return std::to_string(v) + "%"; };
  rows.push_back(force);

  Row performance;
  performance.id = "performance_hud";
  performance.kind = RowKind::choice;
  performance.label = Text{"Performance display", "Exibir desempenho"};
  performance.help = Text{"Shows nothing, the frame rate, or the full panel in the corner.",
                          "Não mostra nada, a taxa de quadros ou o painel completo no canto."};
  performance.values = {Text{"Off", "Desligado"}, Text{"FPS", "FPS"}, Text{"Full", "Completo"}};
  performance.value = 1;
  performance.apply = [&log](int v) { log.applied.push_back(v); };
  rows.push_back(performance);

  Row fullscreen = make_toggle("fullscreen", 1, log);
  fullscreen.label = Text{"Fullscreen", "Tela cheia"};
  fullscreen.help = Text{"Switches between a window and full screen. Same as Alt+Enter.",
                         "Alterna entre janela e tela cheia. Igual a Alt+Enter."};
  rows.push_back(fullscreen);

  Row quit = make_action("quit_game", log, true);
  quit.label = Text{"Quit game", "Sair do jogo"};
  quit.help = Text{"Leaves the game. Progress since the last save is lost.",
                   "Sai do jogo. O progresso desde o último salvamento se perde."};
  quit.question = Text{"Quit the game now?", "Sair do jogo agora?"};
  rows.push_back(quit);
  return rows;
}

void write_pictures(const std::string &folder) {
  std::filesystem::create_directories(folder);
  struct Scene {
    const char *name;
    int selected;
    bool question;
  };
  const Scene scenes[] = {{"first", 0, false}, {"slider", 2, false}, {"last", 7, false}, {"question", 7, true}};
  const int sizes[][2] = {{1920, 1080}, {1280, 720}, {640, 360}};
  const Language languages[] = {Language::en_us, Language::pt_br};
  const char *language_names[] = {"en-US", "pt-BR"};
  for (int li = 0; li < 2; ++li) {
    for (const auto &size : sizes) {
      for (const Scene &scene : scenes) {
        // Pictures at 1280x720 and 640x360 are only of the first row, the other scenes are at 1920x1080.
        if (size[0] != 1920 && std::string(scene.name) != "first") continue;
        Log log;
        Menu menu(realistic_rows(languages[li], log), languages[li]);
        menu.open();
        for (int i = 0; i < scene.selected; ++i) menu.press(Key::down);
        if (scene.question) menu.press(Key::accept);
        Panel panel(size[0], size[1]);
        panel.draw(menu.view());
        const std::string name = std::string("menu-") + language_names[li] + "-" + scene.name + "-" + std::to_string(size[0]) + "x" +
                                 std::to_string(size[1]) + ".bmp";
        const std::filesystem::path path = std::filesystem::path(folder) / name;
        require(write_bmp(path, panel), ("picture written: " + path.string()).c_str());
      }
    }
  }
}

}  // namespace

int main(int argc, char **argv) {
  menu_construction();
  menu_texts();
  menu_selection_wraps();
  menu_toggle_rules();
  menu_choice_rules();
  menu_slider_rules();
  menu_actions();
  menu_question_rules();
  menu_open_close();
  menu_mouse();
  menu_set_value();
  menu_languages();
  menu_revision();
  gesture_rules();
  key_repeat_rules();
  panel_sizes();
  panel_selection_keeps_size();
  panel_places();
  panel_scrolls();
  panel_accents();
  panel_long_label_stops_before_value();
  panel_arrows_dim();
  panel_question();
  panel_odd_input();

  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string(argv[i]) == "--png") write_pictures(argv[i + 1]);
  }

  if (failures != 0) {
    std::printf("overlay_menu_fixture: %d check(s) failed\n", failures);
    return 1;
  }
  std::printf("overlay_menu_fixture: all checks passed\n");
  return 0;
}
