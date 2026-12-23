// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: see overlay_menu_scene.hpp. The colours and the faces are the launcher's (launcher/crates/gt4l-tauri/ui/css/app.css).
#include "overlay_menu_scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace gt4::overlay_menu {

using gt4::overlay::Face;
using gt4::overlay::mix;
using gt4::overlay::rgb;
using gt4::overlay::ShapeKind;

namespace {

constexpr gt4::overlay::Colour kInk = rgb(0x0A0C14), kGraphite = rgb(0x2A2F39), kWhite = rgb(0xFFFFFF), kSilver = rgb(0xDEDEDE), kDim = rgb(0x9AA0A8),
                               kPaper = rgb(0xF8F8F8), kPaperInk = rgb(0x14161B), kAccent = rgb(0x2C6BED);
constexpr float kPi = 3.14159265f;

// The window, in units: one unit is a pixel at 1080 lines. Text stays readable in a small window, which then shows fewer rows.
constexpr float kSmallestUnit = 0.5f;
constexpr float kPanelWidth = 800, kCardWidth = 580, kCardGap = 28;
constexpr float kHeaderHeight = 124, kFooterHeight = 76, kInnerHelpHeight = 104;
constexpr float kTabsHeight = 64;
constexpr float kRowHeight = 60, kRowStep = 65, kSectionHeight = 44, kSide = 24;

gt4::overlay::Colour faded(gt4::overlay::Colour colour, float alpha) {
  colour.a *= alpha;
  return colour;
}
float ease_out(float t) {
  const float left = 1.0f - std::clamp(t, 0.0f, 1.0f);
  return 1.0f - left * left * left;
}
// Moves `now` towards `target`, the same way whatever the frame rate.
void approach(float &now, float target, float rate, float seconds) {
  now += (target - now) * (1.0f - std::exp(-rate * seconds));
  if (std::fabs(target - now) < 0.0005f) now = target;
}

}  // namespace

// ---- The brushes --------------------------------------------------------------------------------------------------------------

gt4::overlay::Shape Scene::box(const Area &area, float radius, const Colour &colour) const {
  Shape shape;
  shape.x = area.x;
  shape.y = area.y;
  shape.w = area.w;
  shape.h = area.h;
  shape.radius = radius;
  shape.colour = shape.colour_end = colour;
  return shape;
}

// The one place where units become pixels and the group's fade, shift and clip are applied.
void Scene::add(Shape shape) {
  if (shapes_.size() >= gt4::overlay::kMaxShapes) return;
  shape.x = (shape.x + shift_x_) * unit_;
  shape.y = (shape.y + shift_y_) * unit_;
  shape.w *= unit_;
  shape.h *= unit_;
  shape.radius *= unit_;
  shape.border *= unit_;
  shape.blur *= unit_;
  shape.opacity *= fade_;
  shape.clip_left = clip_.x * unit_;
  shape.clip_top = clip_.y * unit_;
  shape.clip_right = (clip_.x + clip_.w) * unit_;
  shape.clip_bottom = (clip_.y + clip_.h) * unit_;
  if (shape.opacity > 0.002f) shapes_.push_back(shape);
}

void Scene::line(float x0, float y0, float x1, float y1, float thickness, const Colour &colour) {
  const float length = std::hypot(x1 - x0, y1 - y0) + thickness;
  Shape shape = box({(x0 + x1 - length) / 2, (y0 + y1 - thickness) / 2, length, thickness}, thickness / 2, colour);
  shape.angle = std::atan2(y1 - y0, x1 - x0);
  add(shape);
}

void Scene::arc(float cx, float cy, float radius, float thickness, float start, float sweep, const Colour &colour) {
  Shape shape = box({cx - radius, cy - radius, 2 * radius, 2 * radius}, 0, colour);
  shape.kind = static_cast<float>(ShapeKind::ring);
  shape.border = thickness;
  shape.u = start;
  shape.v = sweep;
  add(shape);
}

void Scene::dot(float cx, float cy, float radius, const Colour &colour) { add(box({cx - radius, cy - radius, 2 * radius, 2 * radius}, radius, colour)); }

void Scene::chevron(float cx, float cy, float size, float thickness, bool right, const Colour &colour) {
  const float tip = right ? size / 2 : -size / 2;
  line(cx - tip, cy - size, cx + tip, cy, thickness, colour);
  line(cx - tip, cy + size, cx + tip, cy, thickness, colour);
}

float Scene::words_width(const std::string &text, Face face, float size, float spacing) {
  return text_.width(text, {face, static_cast<int>(std::lround(size * unit_)), spacing * unit_}) / unit_;
}

float Scene::words(const std::string &text, Face face, float size, float x, float y, const Colour &colour, Align align, float spacing) {
  const TextStyle style{face, static_cast<int>(std::lround(size * unit_)), spacing * unit_};
  const float width = text_.width(text, style) / unit_;
  if (align == Align::centre) x -= width / 2;
  if (align == Align::right) x -= width;
  Shape model;
  model.opacity = fade_;
  model.clip_left = clip_.x * unit_;
  model.clip_top = clip_.y * unit_;
  model.clip_right = (clip_.x + clip_.w) * unit_;
  model.clip_bottom = (clip_.y + clip_.h) * unit_;
  if (fade_ > 0.002f && shapes_.size() + text.size() < gt4::overlay::kMaxShapes) {
    text_.draw(shapes_, text, style, (x + shift_x_) * unit_, (y + shift_y_) * unit_, colour, model);
  }
  return width;
}

// ---- The menu ----------------------------------------------------------------------------------------------------------------

void Scene::open() {
  open_ = true;
  opened_for_ = 0;
  highlight_ = -1;
  scroll_ = 0;
  question_ = 0;
  explained_.clear();
  motions_.clear();
  page_ = 0;
  page_for_ = 10.0f;
  tab_ = 0;
  share_ = busy_for_ = 0;
}

void Scene::close() { open_ = false; }

void Scene::draw(const View &view, Buttons buttons, int window_width, int window_height, float seconds) {
  shapes_.clear();
  seconds_ = std::clamp(seconds, 0.0f, 0.05f);
  clock_ += seconds_;
  opened_for_ += seconds_;
  if (window_height != window_height_) {
    window_height_ = window_height;
    text_.clear();
  }
  const float w = static_cast<float>(window_width), h = static_cast<float>(window_height);
  unit_ = std::min(std::max(h / 1080.0f, kSmallestUnit), w / (kPanelWidth + 40.0f));
  const float width = w / unit_, height = h / unit_;
  openness_ = std::clamp(openness_ + (open_ ? seconds_ / 0.28f : -seconds_ / 0.15f), 0.0f, 1.0f);
  const float shown = open_ ? ease_out(openness_) : openness_ * openness_;

  // The picture behind goes dark, more towards the edges.
  fade_ = shown;
  shift_x_ = shift_y_ = 0;
  clip_ = {0, 0, width, height};
  add(box({0, 0, width, height}, 0, faded(kInk, 0.42f)));
  Shape shade = box({0, 0, width, height}, 0, faded(kInk, 0.0f));
  shade.colour_end = faded(kInk, 0.55f);
  shade.gradient_y = 1;
  add(shade);

  if (view.progress) {
    page_places_.clear();
    places_.clear();
    progress(*view.progress, buttons, width, height);
    return;
  }

  // Another page: its rows come in from the side it is on.
  int page = 0;
  for (std::size_t index = 0; index < view.pages.size(); ++index)
    if (view.pages[index].selected) page = static_cast<int>(index);
  page_for_ += seconds_;
  if (page != page_) {
    page_way_ = page > page_ ? 1.0f : -1.0f;
    page_ = page;
    page_for_ = 0;
    highlight_ = -1;
    scroll_ = 0;
  }

  const float tabs_height = view.pages.empty() ? 0 : kTabsHeight;
  float list_height = 0;
  for (const View::Item &item : view.items) list_height += kRowStep + (item.section.empty() ? 0 : kSectionHeight);
  if (!view.pages.empty()) list_height = std::max(list_height, kRowStep * static_cast<float>(view.most_rows));
  list_height -= kRowStep - kRowHeight;
  const bool has_card = width >= kPanelWidth + kCardGap + kCardWidth + 80;
  const float below = kFooterHeight + (has_card ? 0 : kInnerHelpHeight);
  const float panel_height = std::min(kHeaderHeight + tabs_height + list_height + 10 + below, height - 48);
  const float whole_width = kPanelWidth + (has_card ? kCardGap + kCardWidth : 0);
  const Area panel{(width - whole_width) / 2, (height - panel_height) / 2, kPanelWidth, panel_height};

  shift_x_ = -46.0f * (1.0f - shown);
  const auto glass = [&](const Area &area, float radius) {
    Shape shadow = box({area.x, area.y + 14, area.w, area.h}, radius, faded(rgb(0x000000), 0.5f));
    shadow.blur = 34;
    add(shadow);
    Shape pane = box(area, radius, faded(kInk, 0.70f));
    pane.kind = static_cast<float>(ShapeKind::glass);
    pane.colour_end = faded(rgb(0x1B2130), 0.62f);
    pane.gradient_x = 0.5f;
    pane.gradient_y = -0.7f;
    add(pane);
    Shape edge = box(area, radius, faded(kWhite, 0.20f));
    edge.border = 1.5f;
    edge.colour_end = faded(kWhite, 0.05f);
    edge.gradient_y = 1;
    add(edge);
  };
  glass(panel, 26);

  // Header: the name, what is going on, and a light running along the rule.
  const float left = panel.x + kSide + 16;
  words("GT4RECOMP", Face::title, 29, left, panel.y + 52, kWhite, Align::left, 1.5f);
  const float state_right = panel.x + panel.w - kSide - 16;
  const float state_width = words(view.subtitle, Face::label, 20, state_right, panel.y + 52, kSilver, Align::right, 0.8f);
  const float beat = 0.5f + 0.5f * std::sin(clock_ * 3.2f);
  dot(state_right - state_width - 20, panel.y + 52, 5, mix(faded(kAccent, 0.55f), rgb(0x6C9BFF), beat));
  const float rule_y = panel.y + 94, rule_width = panel.w - 2 * (kSide + 16);
  add(box({left, rule_y, rule_width, 2}, 1, faded(kWhite, 0.12f)));
  const float drawn = ease_out(opened_for_ / 0.7f);
  Shape light = box({left, rule_y - 0.5f, 210 * drawn, 3}, 1.5f, kAccent);
  light.colour_end = faded(kAccent, 0.0f);
  light.gradient_x = 1;
  add(light);

  tabs(view, buttons, {left, panel.y + kHeaderHeight - 18, rule_width, kTabsHeight - 14});
  const float list_top = kHeaderHeight + tabs_height;
  rows(view, {panel.x + kSide, panel.y + list_top, panel.w - 2 * kSide, panel.h - list_top - below - 10});
  if (!has_card) {
    const Area help{left, panel.y + panel.h - below, rule_width, kInnerHelpHeight};
    clip_ = {0, 0, width, height};
    add(box({help.x, help.y, help.w, 1.5f}, 0, faded(kWhite, 0.10f)));
    float y = help.y + 28;
    for (const std::string &line : text_.wrap(view.help, {Face::text, static_cast<int>(std::lround(22 * unit_)), 0}, help.w * unit_, 3)) {
      words(line, Face::text, 22, help.x, y, kSilver);
      y += 29;
    }
  }
  footer(view, buttons, {panel.x, panel.y + panel.h - kFooterHeight, panel.w, kFooterHeight});

  if (has_card) {
    // The card comes a moment after the panel, from the other side.
    const float card_shown = open_ ? ease_out((opened_for_ - 0.07f) / 0.32f) * shown : shown;
    fade_ = card_shown;
    shift_x_ = 46.0f * (1.0f - card_shown);
    const float card_height = std::min(620.0f, panel.h);
    const Area card{panel.x + panel.w + kCardGap, panel.y, kCardWidth, card_height};
    glass(card, 26);
    explain(view, card);
  }

  fade_ = shown;
  shift_x_ = 0;
  if (view.question) asked_ = *view.question;
  approach(question_, view.question ? 1.0f : 0.0f, 20, seconds_);
  if (question_ > 0.01f) question(asked_, width, height);
}

// The names of the pages, with the buttons that change them at the ends.
void Scene::tabs(const View &view, Buttons buttons, const Area &area) {
  page_places_.clear();
  if (view.pages.empty()) return;
  const float middle = area.y + area.h / 2, cap = 46;
  const auto button = [&](float x, const char *name) {
    Shape edge = box({x, middle - 15, cap, 30}, 8, faded(kWhite, 0.45f));
    edge.border = 1.6f;
    add(edge);
    words(name, Face::label, 17, x + cap / 2, middle, kSilver, Align::centre);
  };
  button(area.x, buttons == Buttons::xbox ? "LB" : buttons == Buttons::playstation ? "L1" : "Q");
  button(area.x + area.w - cap, buttons == Buttons::xbox ? "RB" : buttons == Buttons::playstation ? "R1" : "E");
  const float from = area.x + cap + 14, each = (area.w - 2 * (cap + 14)) / static_cast<float>(view.pages.size());
  approach(tab_, static_cast<float>(page_), 18, seconds_);
  Shape pill = box({from + each * tab_ + 5, area.y, each - 10, area.h}, 13, faded(kAccent, 0.95f));
  pill.colour_end = faded(rgb(0x5B8DF7), 0.95f);
  pill.gradient_x = 1;
  Shape glow = box({pill.x + 8, pill.y + 8, pill.w - 16, pill.h - 6}, 14, faded(kAccent, 0.5f));
  glow.blur = 14;
  add(glow);
  add(pill);
  for (std::size_t index = 0; index < view.pages.size(); ++index) {
    const float x = from + each * static_cast<float>(index), near = std::clamp(1.0f - std::fabs(tab_ - static_cast<float>(index)), 0.0f, 1.0f);
    words(view.pages[index].name, Face::label, 21, x + each / 2, middle, mix(kDim, kWhite, near), Align::centre, 1.6f);
    page_places_.push_back({static_cast<int>(x * unit_), static_cast<int>(area.y * unit_), static_cast<int>((x + each) * unit_), static_cast<int>((area.y + area.h) * unit_)});
  }
}

// The menu is gone and the game still waits: how far the work is.
void Scene::progress(const View::Progress &progress, Buttons buttons, float width, float height) {
  busy_for_ += seconds_;
  const float shown = ease_out(busy_for_ / 0.25f), before = fade_;
  fade_ = before * shown;
  const Area area{(width - 720) / 2, (height - 250) / 2 + 16 * (1 - shown), 720, 250};
  Shape shadow = box({area.x, area.y + 14, area.w, area.h}, 24, faded(rgb(0x000000), 0.6f));
  shadow.blur = 36;
  add(shadow);
  Shape pane = box(area, 24, faded(kInk, 0.78f));
  pane.kind = static_cast<float>(ShapeKind::glass);
  pane.colour_end = faded(rgb(0x1B2130), 0.72f);
  pane.gradient_y = 1;
  add(pane);
  const float left = area.x + 40, wide = area.w - 80;
  words(progress.title, Face::strong, 29, left, area.y + 52, kWhite);
  char percent[8];
  std::snprintf(percent, sizeof percent, "%d%%", static_cast<int>(progress.share * 100.0));
  words(percent, Face::strong, 25, left + wide, area.y + 52, rgb(0x8FB3FF), Align::right);
  approach(share_, static_cast<float>(progress.share), 8, seconds_);
  const Area track{left, area.y + 90, wide, 10};
  add(box(track, 5, faded(kWhite, 0.14f)));
  Shape fill = box({track.x, track.y, std::max(track.w * share_, 10.0f), track.h}, 5, kAccent);
  fill.colour_end = rgb(0x7FA8FF);
  fill.gradient_x = 1;
  add(fill);
  const float gleam = std::fmod(clock_ * 0.7f, 1.0f);  // it is alive between two steps
  dot(track.x + track.w * share_ * gleam, track.y + 5, 5, faded(kWhite, 0.8f * (1 - gleam)));
  words(progress.text, Face::text, 21, left, area.y + 136, kSilver);
  const char *back = buttons == Buttons::keyboard ? "Esc" : buttons == Buttons::xbox ? "B" : "O";
  Shape cap = box({left, area.y + 183, 46, 30}, 8, faded(kWhite, 0.45f));
  cap.border = 1.6f;
  add(cap);
  words(back, Face::label, 17, left + 23, area.y + 198, kSilver, Align::centre);
  words(progress.skip, Face::text, 19, left + 60, area.y + 198, kDim);
  fade_ = before;
}

void Scene::rows(const View &view, const Area &area) {
  // Where each row is, and where the selected one wants the list to be.
  std::vector<float> tops;
  float at = 0, selected_top = 0, selected_first = 0;
  for (const View::Item &item : view.items) {
    const float before = at;
    if (!item.section.empty()) at += kSectionHeight;
    tops.push_back(at);
    if (item.selected) {
      selected_top = at;
      selected_first = before;
    }
    at += kRowStep;
  }
  const float most = std::max(0.0f, at - (kRowStep - kRowHeight) - area.h);
  float wanted = scroll_;
  if (selected_first - wanted < 0) wanted = selected_first;
  if (selected_top + kRowHeight - wanted > area.h) wanted = selected_top + kRowHeight - area.h;
  wanted = std::clamp(wanted, 0.0f, most);
  if (highlight_ < 0) {
    highlight_ = selected_top;
    highlight_speed_ = 0;
    scroll_ = wanted;
  }
  approach(scroll_, wanted, 18, seconds_);
  // The selection is a weight on a spring: it leaves fast and settles softly.
  for (int step = 0; step < 4; ++step) {
    const float dt = seconds_ / 4;
    highlight_speed_ += ((selected_top - highlight_) * 1100.0f - highlight_speed_ * 58.0f) * dt;
    highlight_ += highlight_speed_ * dt;
  }

  const float panel_shift = shift_x_, panel_fade = fade_;
  clip_ = {area.x - 30 + panel_shift, area.y - 16, area.w + 60, area.h + 32};  // the rows fade before it, the glow does not
  {
    const Area bar{area.x, area.y + highlight_ - scroll_, area.w, kRowHeight};
    Shape glow = box({bar.x + 6, bar.y + 6, bar.w - 12, bar.h - 4}, 16, faded(kAccent, 0.55f));
    glow.blur = 16;
    add(glow);
    Shape paper = box(bar, 14, kPaper);
    paper.colour_end = rgb(0xDCE6FF);
    paper.gradient_x = 1;
    add(paper);
    Shape mark = box({bar.x + 9, bar.y + 17, 4, bar.h - 34}, 2, kAccent);
    add(mark);
  }

  places_.assign(view.items.size(), {});
  for (std::size_t index = 0; index < view.items.size(); ++index) {
    const View::Item &item = view.items[index];
    // Rows come in one after the other.
    const float opening = opened_for_ - 0.05f - 0.028f * static_cast<float>(index), turning = page_for_ + 0.02f - 0.014f * static_cast<float>(index);
    const float arrived = ease_out(std::min(opening, turning) / 0.26f), way = turning < opening ? page_way_ : -1.0f;
    const Area place{area.x, area.y + tops[index] - scroll_, area.w, kRowHeight};
    // A row that scrolls away goes out before the edge cuts it.
    const float inside = std::min({place.y + place.h * 0.75f - area.y, area.y + area.h - place.y - place.h * 0.25f, 20.0f}) / 20.0f;
    fade_ = panel_fade * arrived * std::max(inside, 0.0f);
    shift_x_ = panel_shift + 26.0f * way * (1.0f - arrived);
    Motion &motion = motions_[item.id];
    if (!item.section.empty() && place.y - 28 > area.y) words(item.section, Face::label, 18, area.x + 26, place.y - 17, faded(kDim, 0.9f), Align::left, 2.4f);
    const float near = std::clamp(1.0f - std::fabs(highlight_ - tops[index]) / (kRowHeight * 0.6f), 0.0f, 1.0f);
    row(item, motion, place, near);

    if (place.y + place.h * 0.5f < area.y || place.y + place.h * 0.5f > area.y + area.h) continue;
    const auto pixels = [this](float left, float top, float right, float bottom) {
      return Rect{static_cast<int>(left * unit_), static_cast<int>(top * unit_), static_cast<int>(right * unit_), static_cast<int>(bottom * unit_)};
    };
    places_[index].row = pixels(place.x, place.y, place.x + place.w, place.y + place.h);
    if (item.kind == RowKind::choice || item.kind == RowKind::slider) {
      const float right = place.x + place.w, start = right - (item.kind == RowKind::slider ? 372.0f : 300.0f);
      places_[index].left_arrow = pixels(start, place.y, start + 48, place.y + place.h);
      places_[index].right_arrow = pixels(right - 52, place.y, right, place.y + place.h);
    }
  }
  fade_ = panel_fade;
  shift_x_ = panel_shift;

  // More rows above or below: the edge of the list says so.
  if (most > 0) {
    const auto more = [&](float y, bool down, float strength) {
      if (strength <= 0) return;
      const float x = area.x + area.w / 2, bob = 2.0f * std::sin(clock_ * 4.0f), way = down ? 1.0f : -1.0f;
      const Colour colour = faded(kWhite, 0.65f * std::min(strength, 1.0f));
      line(x - 12, y + bob - 5 * way, x, y + bob + 4 * way, 3, colour);
      line(x + 12, y + bob - 5 * way, x, y + bob + 4 * way, 3, colour);
    };
    clip_ = {-1e5f, -1e5f, 2e5f, 2e5f};
    more(area.y - 14, false, scroll_ / 20);
    more(area.y + area.h + 5, true, (most - scroll_) / 20);
  }
  clip_ = {-1e5f, -1e5f, 2e5f, 2e5f};
}

void Scene::row(const View::Item &item, Motion &motion, const Area &area, float selected) {
  const float target = item.kind == RowKind::slider ? static_cast<float>(item.fraction) : static_cast<float>(item.number);
  if (!motion.known) {
    motion = {};
    motion.value = target;
    motion.number = item.number;
    motion.known = true;
  }
  if (motion.number != item.number) {
    motion.direction = item.number > motion.number ? 1.0f : -1.0f;
    motion.number = item.number;
    motion.changed = 0;
  }
  motion.changed += seconds_;
  approach(motion.value, target, 20, seconds_);

  const Colour ink = mix(kSilver, kPaperInk, selected), quiet = mix(kDim, rgb(0x4A505C), selected);
  const float middle = area.y + area.h / 2, right = area.x + area.w - 22;
  const float push = 7.0f * selected;  // the selected label steps in
  words(item.label, selected > 0.5f ? Face::strong : Face::text, 25, area.x + 26 + push, middle, ink);

  const float kick = std::exp(-motion.changed * 11.0f);
  const auto arrows = [&](float from, float to) {
    if (selected <= 0.02f) return;
    const Colour can = faded(kAccent, selected), cannot = faded(kPaperInk, 0.18f * selected);
    chevron(from - (motion.direction < 0 ? 5.0f * kick : 0.0f), middle, 7, 3.2f, false, item.can_go_left ? can : cannot);
    chevron(to + (motion.direction > 0 ? 5.0f * kick : 0.0f), middle, 7, 3.2f, true, item.can_go_right ? can : cannot);
  };

  switch (item.kind) {
    case RowKind::toggle: {
      const float on = std::clamp(motion.value, 0.0f, 1.0f);
      const Area track{right - 62, middle - 16, 62, 32};
      add(box(track, 16, mix(mix(kGraphite, rgb(0xB9BEC8), selected), kAccent, on)));
      // The knob stretches while it moves.
      const float stretch = 9.0f * (1.0f - std::fabs(2.0f * on - 1.0f));
      const float knob = 24 + stretch, x = track.x + 4 + (track.w - 8 - knob) * on;
      Shape shadow = box({x, track.y + 6, knob, 24}, 12, faded(rgb(0x000000), 0.35f));
      shadow.blur = 5;
      add(shadow);
      add(box({x, track.y + 4, knob, 24}, 12, kWhite));
      words(item.value, Face::text, 21, track.x - 16, middle, quiet, Align::right);
      break;
    }
    case RowKind::choice: {
      const float from = right - 256, to = right - 8, centre = (from + to) / 2;
      arrows(from, to);
      // The new word comes from the side it was asked from.
      const float arrived = ease_out(motion.changed / 0.22f), before = fade_;
      fade_ *= arrived;
      // At the edge like the other values, between the arrows once the row is selected.
      const float edge = right - words_width(item.value, Face::strong, 22) / 2;
      words(item.value, Face::strong, 22, edge + (centre - edge) * selected + motion.direction * 26.0f * (1.0f - arrived), middle, ink, Align::centre);
      fade_ = before;
      break;
    }
    case RowKind::slider: {
      const float from = right - 328, to = right - 8;
      arrows(from, to);
      const Area track{from + 26, middle - 3, 180, 6};
      const float share = std::clamp(motion.value, 0.0f, 1.0f);
      add(box(track, 3, mix(kGraphite, rgb(0xC3C8D2), selected)));
      Shape fill = box({track.x, track.y, std::max(track.w * share, 6.0f), track.h}, 3, kAccent);
      fill.colour_end = rgb(0x6C9BFF);
      fill.gradient_x = 1;
      add(fill);
      dot(track.x + track.w * share, middle, 9.0f + 3.0f * kick, faded(kAccent, 0.35f + 0.4f * kick));
      dot(track.x + track.w * share, middle, 8, mix(kSilver, kAccent, selected));
      words(item.value, Face::strong, 21, right - 32 * selected, middle, ink, Align::right);
      break;
    }
    case RowKind::action:
      chevron(right - 4 + 4.0f * selected * (0.5f + 0.5f * std::sin(clock_ * 5.0f)), middle, 6, 3, true, faded(mix(kDim, kAccent, selected), 0.35f + 0.65f * selected));
      break;
  }
}

void Scene::footer(const View &view, Buttons buttons, const Area &area) {
  const float y = area.y + area.h / 2 + 2;
  add(box({area.x + kSide + 16, area.y, area.w - 2 * (kSide + 16), 1.5f}, 0, faded(kWhite, 0.10f)));
  float x = area.x + kSide + 16;
  const auto hint = [&](const std::string &text) { x += 12 + words(text, Face::text, 20, x + 12, y, kDim) + 34; };
  const auto key = [&](const std::string &name) {
    const float width = std::max(words_width(name, Face::label, 17) + 18, 32.0f);
    Shape cap = box({x, y - 15, width, 30}, 7, faded(kWhite, 0.55f));
    cap.border = 1.6f;
    add(cap);
    words(name, Face::label, 17, x + width / 2, y, kSilver, Align::centre);
    x += width;
  };
  const auto button = [&](const Colour &colour, const char *letter, int symbol) {
    const float cx = x + 16;
    dot(cx, y, 16, faded(kInk, 0.8f));
    arc(cx, y, 16, 1.8f, 0, 2 * kPi, faded(colour, 0.9f));
    if (letter != nullptr) {
      words(letter, Face::strong, 18, cx, y, colour, Align::centre);
    } else if (symbol == 0) {  // cross
      line(cx - 5.5f, y - 5.5f, cx + 5.5f, y + 5.5f, 2.6f, colour);
      line(cx - 5.5f, y + 5.5f, cx + 5.5f, y - 5.5f, 2.6f, colour);
    } else {  // circle
      arc(cx, y, 8.5f, 2.6f, 0, 2 * kPi, colour);
    }
    x += 32;
  };

  if (buttons == Buttons::keyboard) {
    for (const float way : {-1.0f, 1.0f}) {  // the up and down arrows
      Shape cap = box({x, y - 15, 30, 30}, 7, faded(kWhite, 0.55f));
      cap.border = 1.6f;
      add(cap);
      line(x + 9, y - 3 * way, x + 15, y + 3 * way, 2.4f, kSilver);
      line(x + 21, y - 3 * way, x + 15, y + 3 * way, 2.4f, kSilver);
      x += way < 0 ? 34 : 30;
    }
    hint(view.choose);
    key("Enter");
    hint(view.change);
    key("Esc");
    hint(view.leave);
    return;
  }
  const float cx = x + 16;  // the directional pad
  add(box({cx - 14, y - 5, 28, 10}, 3, kSilver));
  add(box({cx - 5, y - 14, 10, 28}, 3, kSilver));
  x += 32;
  hint(view.choose);
  const bool xbox = buttons == Buttons::xbox;
  button(xbox ? rgb(0x7BD35A) : rgb(0x8FB6F5), xbox ? "A" : nullptr, 0);
  hint(view.change);
  button(xbox ? rgb(0xF06A5E) : rgb(0xF28C97), xbox ? "B" : nullptr, 1);
  hint(view.leave);
}

// The card beside the panel: a moving picture of the selected setting, its name and its help.
void Scene::explain(const View &view, const Area &area) {
  const View::Item *selected = nullptr;
  for (const View::Item &item : view.items)
    if (item.selected) selected = &item;
  if (selected == nullptr) return;
  if (explained_ != selected->id) {
    explained_ = selected->id;
    explained_for_ = 0;
  }
  explained_for_ += seconds_;

  const Area stage{area.x + 20, area.y + 20, area.w - 40, 330};
  Shape floor = box(stage, 16, faded(rgb(0x05070C), 0.55f));
  floor.colour_end = faded(rgb(0x16254A), 0.75f);
  floor.gradient_x = 0.4f;
  floor.gradient_y = 0.8f;
  add(floor);
  const float before = fade_, shift = shift_y_, arrived = ease_out(explained_for_ / 0.28f);
  fade_ = before * arrived;
  shift_y_ = shift + 14.0f * (1.0f - arrived);
  clip_ = {stage.x + shift_x_, stage.y, stage.w, stage.h};
  picture(*selected, motions_[selected->id], view.language, stage);
  clip_ = {-1e5f, -1e5f, 2e5f, 2e5f};

  const float left = area.x + 34, width = area.w - 68;
  words(selected->label, Face::strong, 28, left, stage.y + stage.h + 42, kWhite);
  float y = stage.y + stage.h + 86;
  for (const std::string &line : text_.wrap(view.help, {Face::text, static_cast<int>(std::lround(22 * unit_)), 0}, width * unit_, 5)) {
    words(line, Face::text, 22, left, y, kSilver);
    y += 31;
  }
  fade_ = before;
  shift_y_ = shift;
}

void Scene::question(const View::Question &question, float width, float height) {
  const float before = fade_, shown = question_;
  fade_ = before * shown;
  add(box({0, 0, width, height}, 0, faded(kInk, 0.55f)));
  const std::vector<std::string> lines = text_.wrap(question.text, {Face::strong, static_cast<int>(std::lround(27 * unit_)), 0}, 600 * unit_, 3);
  const float w = 700, h = 156 + 38 * static_cast<float>(lines.size());
  const float grow = 0.94f + 0.06f * shown;
  const Area area{(width - w * grow) / 2, (height - h * grow) / 2 + 18 * (1 - shown), w * grow, h * grow};
  Shape shadow = box({area.x, area.y + 14, area.w, area.h}, 24, faded(rgb(0x000000), 0.6f));
  shadow.blur = 36;
  add(shadow);
  Shape pane = box(area, 24, rgb(0x171B25));
  pane.colour_end = rgb(0x0E1119);
  pane.gradient_y = 1;
  add(pane);
  Shape edge = box(area, 24, faded(kWhite, 0.22f));
  edge.border = 1.5f;
  edge.colour_end = faded(kWhite, 0.06f);
  edge.gradient_y = 1;
  add(edge);
  float y = area.y + 52;
  for (const std::string &line : lines) {
    words(line, Face::strong, 27, width / 2, y, kWhite, Align::centre);
    y += 38;
  }
  approach(answer_, question.yes_selected ? 0.0f : 1.0f, 24, seconds_);
  const float button_width = (area.w - 3 * 28) / 2, top = area.y + area.h - 28 - 58;
  const float yes_x = area.x + 28, no_x = yes_x + button_width + 28;
  for (const float x : {yes_x, no_x}) add(box({x, top, button_width, 58}, 14, faded(kWhite, 0.08f)));
  Shape glow = box({yes_x + (no_x - yes_x) * answer_ + 5, top + 6, button_width - 10, 54}, 14, faded(kAccent, 0.55f));
  glow.blur = 14;
  add(glow);
  add(box({yes_x + (no_x - yes_x) * answer_, top, button_width, 58}, 14, kPaper));
  words(question.yes, Face::strong, 24, yes_x + button_width / 2, top + 29, mix(kPaperInk, kSilver, answer_), Align::centre);
  words(question.no, Face::strong, 24, no_x + button_width / 2, top + 29, mix(kSilver, kPaperInk, answer_), Align::centre);
  const auto pixels = [this](float x, float y0, float w0, float h0) {
    return Rect{static_cast<int>(x * unit_), static_cast<int>(y0 * unit_), static_cast<int>((x + w0) * unit_), static_cast<int>((y0 + h0) * unit_)};
  };
  yes_place_ = pixels(yes_x, top, button_width, 58);
  no_place_ = pixels(no_x, top, button_width, 58);
  fade_ = before;
}

}  // namespace gt4::overlay_menu
