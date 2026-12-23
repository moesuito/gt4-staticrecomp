// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: our own menu, drawn over the game (docs/tasks/RC18-OVERLAY-MENU.md). This header is the menu itself: its rows, how
// it answers a key, and what it shows. It knows nothing of the window, the renderer, the pad or the game:
//   native/overlay_menu_scene.*  turns a View into moving shapes;
//   native/overlay_menu_host.*   opens the menu, reads the input, holds the game still and applies the rows;
//   native/hw_gs/hud/hw_shape_layer.*  puts the shapes on screen.
// Everything here runs on one thread (the emulation thread, while the game is held).
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace gt4::overlay_menu {

enum class Language { en_us, pt_br };

// A text in both languages, UTF-8.
struct Text {
  std::string en, pt;
  const std::string &in(Language language) const { return language == Language::pt_br ? pt : en; }
};

enum class Key { up, down, left, right, accept, back };

enum class RowKind {
  toggle,  // value 0 or 1; left, right and accept change it
  choice,  // value is an index of `values`; left and right step through them and stop at the ends; accept steps and wraps
  slider,  // value from minimum to maximum by `step`; left and right change it, accept does nothing
  action,  // accept runs it (after the question, when `question` is set)
};

struct Row {
  std::string id;  // the launcher's settings id, or the action's own name
  RowKind kind = RowKind::toggle;
  Text section;              // the group's heading, on its first row; empty on the others
  Text label;
  Text help;                 // one or two sentences, shown while the row is selected
  std::vector<Text> values;  // choice: the names. toggle: empty means Off/On ("Desligado"/"Ligado")
  int value = 0;
  int minimum = 0, maximum = 1, step = 1;         // slider
  std::function<std::string(int)> value_text;     // slider: the shown text ("1.25x"); empty shows the number
  std::function<void(int)> apply;                 // the value changed; called at once, once per change
  std::function<void()> run;                      // action
  std::optional<Text> question;                   // action: asked first, with No selected
};

// What the panel draws. Texts are already in the menu's language.
struct View {
  struct Item {
    std::string id;
    std::string section;     // drawn above the item when not empty
    std::string label;
    std::string value;       // empty for an action
    RowKind kind = RowKind::toggle;
    bool selected = false;
    bool can_go_left = false, can_go_right = false;  // the arrows beside the value
    double fraction = 0.0;   // slider: 0..1
    int number = 0;          // the value itself
  };
  struct Question {
    std::string text, yes, no;
    bool yes_selected = false;
  };
  std::string title;
  std::vector<Item> items;
  std::string help;                  // of the selected row
  std::optional<Question> question;  // drawn over the rows
  std::string subtitle;              // what is going on: the game is paused
  std::string choose, change, leave; // what the buttons do, for the footer
  Language language = Language::en_us;
};

class Menu {
public:
  // `rows` may not be empty. Throws std::invalid_argument for a row that cannot work (no id, a choice without values, a value
  // out of range, a slider whose step is not positive, an action without `run`).
  Menu(std::vector<Row> rows, Language language);

  bool is_open() const { return open_; }
  bool asking() const { return asking_; }
  void open();   // selects the first row; no question
  void close();
  void press(Key key);  // ignored while closed. Back closes the question, then the menu

  // The mouse. `row` is an index of the view's items; both are ignored while closed, out of range or while a question is asked.
  void point_at(int row);
  void click(int row, bool on_left_arrow, bool on_right_arrow);  // selects it, then left, right or accept

  // The mouse on a question's answer: chooses it, or gives it. Ignored while nothing is asked.
  void point_at_answer(bool yes);
  void answer(bool yes);

  // The menu's own language, at once.
  void set_language(Language language);
  Language language() const { return language_; }

  // A value changed outside the menu (Alt+Enter changed fullscreen): shown, not applied. Unknown ids are ignored.
  void set_value(const std::string &id, int value);

  View view() const;
  // Changes whenever view() may have changed, so the panel is drawn only then.
  std::uint64_t revision() const { return revision_; }

private:
  void change(Row &row, int value);

  std::vector<Row> rows_;
  Language language_;
  bool open_ = false;
  int selected_ = 0;
  bool asking_ = false, yes_selected_ = false;
  std::uint64_t revision_ = 1;
};

// The controller's shortcut: Select and Start held together. One update per VBlank.
//   - both buttons are kept from the game from the moment they are down together, until both are released, so the game neither
//     pauses nor changes the camera (the first of the two may have reached it already);
//   - after kHoldVblanks the menu opens, once per hold.
class OpenGesture {
public:
  static constexpr int kHoldVblanks = 60;
  struct Result {
    bool hide_from_game = false;
    bool open = false;
  };
  Result update(bool select_down, bool start_down);

private:
  int held_ = 0;
  bool hiding_ = false;
};

// Turns held keys into presses: one at once, then after kRepeatDelay updates one every kRepeatEvery, for up, down, left and right
// only (accept and back never repeat). `down[k]` is indexed by Key. After reset(), a key already down gives nothing until it is
// released: the press that opened the menu must not act in it.
class KeyRepeat {
public:
  static constexpr int kKeys = 6;
  static constexpr int kRepeatDelay = 24;
  static constexpr int kRepeatEvery = 5;
  std::vector<Key> update(const bool (&down)[kKeys]);
  void reset();

private:
  int held_[kKeys] = {};
  bool ignore_[kKeys] = {};
};

}  // namespace gt4::overlay_menu
