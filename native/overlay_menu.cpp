// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the menu's rows, keys, questions and the Select + Start shortcut. See overlay_menu.hpp for the rules.
#include "overlay_menu.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace gt4::overlay_menu {
namespace {

constexpr const char *kTitle = "GT4Recomp";

struct Words {
  const char *subtitle, *choose, *change, *leave, *yes, *no, *on, *off;
};

const Words &words_for(Language language) {
  static const Words english{"Game paused", "Choose", "Change", "Back", "Yes", "No", "On", "Off"};
  static const Words portuguese{"Jogo pausado", "Escolher", "Alterar", "Voltar", "Sim", "Não", "Ligado", "Desligado"};
  return language == Language::pt_br ? portuguese : english;
}

// Why: a row that cannot work fails when the menu is built, not on the first key press in a race.
void validate_row(const Row &row) {
  if (row.id.empty()) throw std::invalid_argument("overlay menu: a row has no id");
  switch (row.kind) {
    case RowKind::toggle:
      if (row.value != 0 && row.value != 1) throw std::invalid_argument("overlay menu: toggle " + row.id + " has a value other than 0 or 1");
      if (!row.values.empty() && row.values.size() != 2) throw std::invalid_argument("overlay menu: toggle " + row.id + " takes two names or none");
      break;
    case RowKind::choice:
      if (row.values.empty()) throw std::invalid_argument("overlay menu: choice " + row.id + " has no values");
      if (row.value < 0 || row.value >= static_cast<int>(row.values.size())) throw std::invalid_argument("overlay menu: choice " + row.id + " is out of range");
      break;
    case RowKind::slider:
      if (row.step <= 0) throw std::invalid_argument("overlay menu: slider " + row.id + " has a step that is not positive");
      if (row.minimum > row.maximum) throw std::invalid_argument("overlay menu: slider " + row.id + " has a minimum above its maximum");
      if (row.value < row.minimum || row.value > row.maximum) throw std::invalid_argument("overlay menu: slider " + row.id + " is out of range");
      break;
    case RowKind::action:
      if (!row.run) throw std::invalid_argument("overlay menu: action " + row.id + " has no run");
      break;
  }
}

// Whether `value` is a value the row can hold.
bool accepts_value(const Row &row, int value) {
  switch (row.kind) {
    case RowKind::toggle: return value == 0 || value == 1;
    case RowKind::choice: return value >= 0 && value < static_cast<int>(row.values.size());
    case RowKind::slider: return value >= row.minimum && value <= row.maximum;
    case RowKind::action: return false;
  }
  return false;
}

bool repeats(Key key) {
  return key == Key::up || key == Key::down || key == Key::left || key == Key::right;
}

// The value a value row moves to on left, right or accept; empty when it stays (a choice at its end, a slider at its limit).
std::optional<int> proposed_value(const Row &row, Key key) {
  switch (row.kind) {
    case RowKind::toggle:
      return 1 - row.value;  // left, right and accept all flip it
    case RowKind::choice: {
      const int count = static_cast<int>(row.values.size());
      if (key == Key::accept) return (row.value + 1) % count;  // accept wraps
      const int next = row.value + (key == Key::right ? 1 : -1);
      if (next >= 0 && next < count) return next;
      return std::nullopt;
    }
    case RowKind::slider: {
      if (key == Key::accept) return std::nullopt;
      const int next = row.value + (key == Key::right ? row.step : -row.step);
      const int clamped = std::clamp(next, row.minimum, row.maximum);
      if (clamped == row.value) return std::nullopt;
      return clamped;
    }
    case RowKind::action:
      return std::nullopt;
  }
  return std::nullopt;
}

}  // namespace

Menu::Menu(std::vector<Row> rows, Language language, std::vector<Text> pages) : rows_(std::move(rows)), pages_(std::move(pages)), language_(language) {
  if (rows_.empty()) throw std::invalid_argument("overlay menu: no rows");
  const int count = std::max(static_cast<int>(pages_.size()), 1);
  for (const Row &row : rows_) {
    validate_row(row);
    if (row.page < 0 || row.page >= count) throw std::invalid_argument("overlay menu: row " + row.id + " is on a page that does not exist");
  }
  for (int page = 0; page < count; ++page) {
    if (first_row(page) < 0) throw std::invalid_argument("overlay menu: a page has no rows");
    row_of_page_.push_back(first_row(page));
  }
}

int Menu::first_row(int page) const {
  for (std::size_t i = 0; i < rows_.size(); ++i)
    if (rows_[i].page == page) return static_cast<int>(i);
  return -1;
}

int Menu::row_of_item(int item) const {
  for (std::size_t i = 0; i < rows_.size() && item >= 0; ++i)
    if (rows_[i].page == page_ && item-- == 0) return static_cast<int>(i);
  return -1;
}

void Menu::open() {
  open_ = true;
  page_ = 0;
  for (std::size_t page = 0; page < row_of_page_.size(); ++page) row_of_page_[page] = first_row(static_cast<int>(page));
  selected_ = row_of_page_[0];
  asking_ = false;
  yes_selected_ = false;
  ++revision_;
}

void Menu::close() {
  if (!open_) return;
  open_ = false;
  asking_ = false;
  yes_selected_ = false;
  ++revision_;
}

void Menu::press(Key key) {
  if (!open_) return;
  const int count = static_cast<int>(rows_.size());

  if (asking_) {
    switch (key) {
      case Key::up:
      case Key::down:
      case Key::left:
      case Key::right:
        yes_selected_ = !yes_selected_;
        ++revision_;
        return;
      case Key::accept: {
        // Why: the question closes before the action runs, so the action sees the menu as it is after the answer.
        const bool yes = yes_selected_;
        asking_ = false;
        yes_selected_ = false;
        ++revision_;
        if (yes) rows_[static_cast<std::size_t>(selected_)].run();
        return;
      }
      case Key::back:
        asking_ = false;
        yes_selected_ = false;
        ++revision_;
        return;
      case Key::previous_page:
      case Key::next_page:
        return;
    }
    return;
  }

  Row &row = rows_[static_cast<std::size_t>(selected_)];
  switch (key) {
    case Key::up:
    case Key::down: {
      const int delta = key == Key::up ? -1 : 1;
      int next = selected_;
      do next = ((next + delta) % count + count) % count;  // wraps both ways, within the page
      while (rows_[static_cast<std::size_t>(next)].page != page_);
      if (next != selected_) {
        selected_ = next;
        ++revision_;
      }
      return;
    }
    case Key::back:
      close();
      return;
    case Key::previous_page:
    case Key::next_page: {
      const int pages = static_cast<int>(row_of_page_.size());
      show_page((page_ + (key == Key::next_page ? 1 : pages - 1)) % pages);
      return;
    }
    case Key::left:
    case Key::right:
    case Key::accept:
      if (row.kind == RowKind::action) {
        if (key != Key::accept) return;
        if (row.question) {
          asking_ = true;
          yes_selected_ = false;
          ++revision_;
        } else {
          row.run();
        }
        return;
      }
      if (const std::optional<int> next = proposed_value(row, key)) change(row, *next);
      return;
  }
}

void Menu::change(Row &row, int value) {
  if (value == row.value) return;  // a choice at its end, a slider at its limit
  row.value = value;
  ++revision_;
  if (row.apply) row.apply(value);
}

void Menu::show_page(int page) {
  if (!open_ || asking_ || page == page_ || page < 0 || page >= static_cast<int>(row_of_page_.size())) return;
  row_of_page_[static_cast<std::size_t>(page_)] = selected_;
  page_ = page;
  selected_ = row_of_page_[static_cast<std::size_t>(page)];
  ++revision_;
}

void Menu::point_at(int item) {
  if (!open_ || asking_) return;
  const int row = row_of_item(item);
  if (row < 0) return;
  if (row != selected_) {
    selected_ = row;
    ++revision_;
  }
}

void Menu::click(int item, bool on_left_arrow, bool on_right_arrow) {
  if (!open_ || asking_ || row_of_item(item) < 0) return;
  point_at(item);
  if (on_left_arrow) {
    press(Key::left);
  } else if (on_right_arrow) {
    press(Key::right);
  } else {
    press(Key::accept);
  }
}

void Menu::point_at_answer(bool yes) {
  if (!open_ || !asking_ || yes_selected_ == yes) return;
  yes_selected_ = yes;
  ++revision_;
}

void Menu::answer(bool yes) {
  if (!open_ || !asking_) return;
  point_at_answer(yes);
  press(Key::accept);
}

void Menu::set_language(Language language) {
  if (language == language_) return;
  language_ = language;
  ++revision_;
}

void Menu::set_value(const std::string &id, int value) {
  for (Row &row : rows_) {
    if (row.id != id) continue;  // the first row with this id
    if (row.kind == RowKind::action || !accepts_value(row, value) || row.value == value) return;
    row.value = value;  // shown only: the launcher or the game already has this value
    ++revision_;
    return;
  }
}

View Menu::view() const {
  const Words &words = words_for(language_);
  View view;
  view.title = kTitle;
  view.subtitle = words.subtitle;
  view.choose = words.choose;
  view.change = words.change;
  view.leave = words.leave;
  view.language = language_;
  for (std::size_t page = 0; page < pages_.size(); ++page) view.pages.push_back({pages_[page].in(language_), static_cast<int>(page) == page_});
  for (int page = 0; page < static_cast<int>(row_of_page_.size()); ++page)
    view.most_rows = std::max(view.most_rows, static_cast<int>(std::count_if(rows_.begin(), rows_.end(), [page](const Row &row) { return row.page == page; })));
  view.items.reserve(rows_.size());
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const Row &row = rows_[i];
    if (row.page != page_) continue;
    View::Item item;
    item.id = row.id;
    item.section = row.section.in(language_);
    item.label = row.label.in(language_);
    item.number = row.value;
    item.kind = row.kind;
    item.selected = static_cast<int>(i) == selected_;
    switch (row.kind) {
      case RowKind::toggle:
        item.value = row.values.empty() ? std::string(row.value == 1 ? words.on : words.off) : row.values[static_cast<std::size_t>(row.value)].in(language_);
        item.can_go_left = true;
        item.can_go_right = true;
        break;
      case RowKind::choice:
        item.value = row.values[static_cast<std::size_t>(row.value)].in(language_);
        item.can_go_left = row.value > 0;
        item.can_go_right = row.value + 1 < static_cast<int>(row.values.size());
        break;
      case RowKind::slider: {
        item.value = row.value_text ? row.value_text(row.value) : std::to_string(row.value);
        const double span = static_cast<double>(row.maximum) - static_cast<double>(row.minimum);
        item.fraction = span > 0.0 ? std::clamp((row.value - row.minimum) / span, 0.0, 1.0) : 0.0;
        item.can_go_left = row.value > row.minimum;
        item.can_go_right = row.value < row.maximum;
        break;
      }
      case RowKind::action:
        break;
    }
    view.items.push_back(std::move(item));
  }
  view.help = rows_[static_cast<std::size_t>(selected_)].help.in(language_);
  if (asking_) {
    const Row &row = rows_[static_cast<std::size_t>(selected_)];
    View::Question question;
    question.text = row.question->in(language_);
    question.yes = words.yes;
    question.no = words.no;
    question.yes_selected = yes_selected_;
    view.question = std::move(question);
  }
  return view;
}

View Menu::busy_view(int done, int total) const {
  const bool portuguese = language_ == Language::pt_br;
  View view;
  view.title = kTitle;
  view.language = language_;
  View::Progress progress;
  progress.title = portuguese ? "Preparando os gráficos" : "Preparing the graphics";
  progress.text = std::to_string(done) + (portuguese ? " de " : " of ") + std::to_string(total) +
                  (portuguese ? ". Isso acontece só na primeira vez de cada resolução." : ". This happens only the first time for each resolution.");
  progress.skip = portuguese ? "Pular: a imagem é a mesma, só mais pesada desta vez" : "Skip: the same picture, only heavier this time";
  progress.share = total > 0 ? std::clamp(static_cast<double>(done) / total, 0.0, 1.0) : 0.0;
  view.progress = std::move(progress);
  return view;
}

// The shortcut: both buttons down together, held for kHoldVblanks updates.
OpenGesture::Result OpenGesture::update(bool select_down, bool start_down) {
  Result result;
  const bool both = select_down && start_down;
  if (both) {
    hiding_ = true;  // from the first update they are down together
  } else if (!select_down && !start_down) {
    hiding_ = false;  // both released: the game gets the buttons back
  }
  if (!both) {
    held_ = 0;  // an early release starts the count again
  } else if (held_ < kHoldVblanks) {
    ++held_;
    result.open = held_ == kHoldVblanks;  // once per hold: the count stops here until a release
  }
  result.hide_from_game = hiding_;
  return result;
}

// Each key keeps a countdown: `held_` is 0 when the key is up, otherwise the updates left to the next press plus one.
std::vector<Key> KeyRepeat::update(const bool (&down)[kKeys]) {
  std::vector<Key> presses;
  for (int index = 0; index < kKeys; ++index) {
    const Key key = static_cast<Key>(index);
    if (!down[index]) {
      held_[index] = 0;
      ignore_[index] = false;
      continue;
    }
    if (ignore_[index]) continue;  // down before reset(): nothing until it is released
    if (held_[index] == 0) {
      presses.push_back(key);
      held_[index] = repeats(key) ? kRepeatDelay + 1 : 1;
      continue;
    }
    if (!repeats(key)) continue;
    int countdown = held_[index] - 1;
    if (countdown > 0) --countdown;
    if (countdown == 0) {
      presses.push_back(key);
      countdown = kRepeatEvery;
    }
    held_[index] = countdown + 1;
  }
  return presses;
}

void KeyRepeat::reset() {
  for (int index = 0; index < kKeys; ++index) {
    held_[index] = 0;
    ignore_[index] = true;
  }
}

}  // namespace gt4::overlay_menu
