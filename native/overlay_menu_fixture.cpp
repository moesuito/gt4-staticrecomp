// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the menu's rules: rows, keys, questions, languages, the shortcut, key repeat.
#include "overlay_menu.hpp"

#include <cstdint>
#include <cstdio>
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
  require(en.subtitle == "Game paused" && en.choose == "Choose" && en.change == "Change" && en.leave == "Back", "menu: English words");
  require(en.help == "Help of the toggle.", "menu: help of the selected row");
  require(en.items[0].value == "Off", "menu: a toggle without names shows Off");

  Menu portuguese(rules_rows(log), Language::pt_br);
  portuguese.open();
  portuguese.press(Key::accept);
  View pt = portuguese.view();
  require(pt.subtitle == "Jogo pausado" && pt.choose == "Escolher" && pt.change == "Alterar" && pt.leave == "Voltar", "menu: Portuguese words");
  const std::uint64_t before = portuguese.revision();
  portuguese.set_language(Language::en_us);
  require(portuguese.view().items[0].value == "On" && portuguese.view().language == Language::en_us && portuguese.revision() != before,
          "menu: the language changes while it is open");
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
  require(menu.view().items[0].number == 1, "toggle: the view shows it on");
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
  require(menu.view().items[0].number == 1 && log.applied.empty(), "set_value: shown on the toggle, not applied");
  require(menu.revision() != before, "set_value: a change moves the revision");
  menu.set_value("nope", 1);
  menu.set_value("t", 5);
  menu.set_value("quit", 1);
  require(log.applied.empty() && menu.view().items[0].number == 1, "set_value: unknown ids, invalid values and actions are ignored");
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
  menu.answer(false);
  require(log.runs == 0 && !menu.asking(), "question: the mouse on No");
  menu.press(Key::accept);
  menu.point_at_answer(true);
  require(menu.view().question->yes_selected, "question: the mouse over Yes");
  menu.answer(true);
  require(log.runs == 1 && !menu.asking(), "question: the mouse on Yes");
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

// TASK-222: pages: each has its rows, up and down stay on one, and a page remembers its row while the menu is open.
void menu_pages() {
  Log log;
  const auto build = [&log] {
    std::vector<Row> rows{make_toggle("a", 0, log), make_toggle("b", 0, log), make_toggle("c", 0, log), make_toggle("d", 0, log)};
    rows[1].page = rows[2].page = 1;
    return rows;
  };
  const std::vector<Text> pages{{"One", "Um"}, {"Two", "Dois"}};
  require(throws_invalid([&] { Menu(build(), Language::en_us); }), "pages: a row on a page that does not exist is refused");
  require(throws_invalid([&] { Menu(build(), Language::en_us, {{"1", "1"}, {"2", "2"}, {"3", "3"}}); }), "pages: a page without rows is refused");
  Menu menu(build(), Language::en_us, pages);
  menu.open();
  const View first = menu.view();
  require(first.pages.size() == 2 && first.pages[0].selected && !first.pages[1].selected && first.items.size() == 2 && first.most_rows == 2, "pages: the first page opens");
  require(first.items[1].id == "d", "pages: a page has only its rows, in their order");
  menu.press(Key::down);
  require(menu.view().items[1].selected, "pages: down skips the rows of other pages");
  menu.press(Key::down);
  require(menu.view().items[0].selected, "pages: and wraps within the page");
  menu.press(Key::up);
  menu.press(Key::next_page);
  require(menu.view().pages[1].selected && menu.view().items[0].id == "b" && menu.view().items[0].selected, "pages: the next page, on its first row");
  menu.point_at(1);
  menu.click(1, false, false);
  require(log.applied == std::vector<int>{1} && menu.view().items[1].number == 1, "pages: the mouse acts on the row it shows");
  menu.press(Key::next_page);
  require(menu.view().pages[0].selected && menu.view().items[1].selected, "pages: round again, on the row that was left");
  menu.press(Key::previous_page);
  require(menu.view().items[1].selected, "pages: the previous page, on the row that was left");
  menu.show_page(0);
  menu.show_page(5);
  require(menu.view().pages[0].selected, "pages: a page is chosen by its name; one that does not exist is ignored");
  menu.close();
  menu.open();
  require(menu.view().items[0].selected && menu.view().pages[0].selected, "pages: opened again, everything starts over");
  Menu single({make_toggle("a", 0, log)}, Language::en_us);
  single.open();
  single.press(Key::next_page);
  require(single.view().pages.empty() && single.is_open(), "pages: a menu without pages ignores the keys");
  const View busy = menu.busy_view(30, 120);
  require(busy.progress && busy.progress->share == 0.25 && !busy.progress->text.empty() && !busy.progress->skip.empty(), "pages: how far the work is");
}

}  // namespace

int main() {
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
  menu_pages();
  gesture_rules();
  key_repeat_rules();

  if (failures != 0) {
    std::printf("overlay_menu_fixture: %d check(s) failed\n", failures);
    return 1;
  }
  std::printf("overlay_menu_fixture: all checks passed\n");
  return 0;
}
