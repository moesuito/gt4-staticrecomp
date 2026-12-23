// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: how the menu looks and moves. It takes the menu's View and the time and gives the shapes of this moment: the glass panel
// that slides in, the selection that glides from row to row, switches and sliders that follow their values, and a small moving
// picture that explains the selected setting. Everything eases towards what the View says, so a key never waits for an animation.
#pragma once

#include "overlay_menu.hpp"
#include "overlay_shapes.hpp"
#include "overlay_text.hpp"

#include <map>
#include <string>
#include <vector>

namespace gt4::overlay_menu {

struct Rect {
  int left = 0, top = 0, right = 0, bottom = 0;
  bool contains(int x, int y) const { return x >= left && x < right && y >= top && y < bottom; }
};

// The buttons the footer names: those of the device used last.
enum class Buttons { keyboard, xbox, playstation };

class Scene {
public:
  // The menu opens: everything starts from nothing.
  void open();
  // The menu closed: the scene goes out by itself; gone() says when.
  void close();
  bool gone() const { return !open_ && openness_ <= 0.0f; }
  bool closing() const { return !open_; }

  // One picture, `seconds` after the last one (long pauses count as one frame).
  void draw(const View &view, Buttons buttons, int window_width, int window_height, float seconds);
  const std::vector<gt4::overlay::Shape> &shapes() const { return shapes_; }
  const gt4::overlay::Atlas &atlas() const { return text_.atlas(); }

  // Where the last draw() put things, in window pixels. An item scrolled out of sight has an empty rectangle.
  struct ItemPlace {
    Rect row, left_arrow, right_arrow;
  };
  const std::vector<ItemPlace> &places() const { return places_; }
  // The names of the pages; empty without pages.
  const std::vector<Rect> &page_places() const { return page_places_; }
  // The answers of a question, while one is asked.
  const Rect &yes_place() const { return yes_place_; }
  const Rect &no_place() const { return no_place_; }

private:
  struct Motion {              // what one row shows now, on its way to what the View says
    float value = 0;           // toggle, slider and choice alike
    float changed = 10.0f;     // seconds since the value changed
    float direction = 1.0f;    // of that change
    int number = 0;
    bool known = false;
  };
  struct Area {
    float x = 0, y = 0, w = 0, h = 0;
  };
  using Shape = gt4::overlay::Shape;
  using Colour = gt4::overlay::Colour;
  using TextStyle = gt4::overlay::TextStyle;

  // Everything below is in units of 1/1080 of a 1080p window; add() turns them into pixels.
  Shape box(const Area &area, float radius, const Colour &colour) const;
  void add(Shape shape);
  void line(float x0, float y0, float x1, float y1, float thickness, const Colour &colour);
  void arc(float cx, float cy, float radius, float thickness, float start, float sweep, const Colour &colour);
  void dot(float cx, float cy, float radius, const Colour &colour);
  void chevron(float cx, float cy, float size, float thickness, bool right, const Colour &colour);
  enum class Align { left, centre, right };
  float words(const std::string &text, gt4::overlay::Face face, float size, float x, float y, const Colour &colour, Align align = Align::left, float spacing = 0);
  float words_width(const std::string &text, gt4::overlay::Face face, float size, float spacing = 0);

  void tabs(const View &view, Buttons buttons, const Area &area);
  void progress(const View::Progress &progress, Buttons buttons, float width, float height);
  void rows(const View &view, const Area &area);
  void row(const View::Item &item, Motion &motion, const Area &area, float selected);
  void footer(const View &view, Buttons buttons, const Area &area);
  void explain(const View &view, const Area &area);
  void picture(const View::Item &item, const Motion &motion, Language language, const Area &area);
  void question(const View::Question &question, float width, float height);

  gt4::overlay::TextPainter text_;
  std::vector<Shape> shapes_;
  std::vector<ItemPlace> places_;
  Rect yes_place_, no_place_;
  std::vector<Rect> page_places_;
  int page_ = 0;                 // the page of the last picture
  float page_for_ = 10.0f, page_way_ = 1, tab_ = 0, share_ = 0, busy_for_ = 0;
  std::map<std::string, Motion> motions_;
  int window_height_ = 0;
  float unit_ = 1;               // pixels per unit
  float seconds_ = 0, clock_ = 0;
  bool open_ = false;
  float openness_ = 0, opened_for_ = 0;
  float highlight_ = -1, highlight_speed_ = 0, scroll_ = 0;
  std::string explained_;        // the row the picture is about
  float explained_for_ = 0;
  float question_ = 0, answer_ = 0;
  View::Question asked_;
  // Set while a group of shapes is drawn: added to every one.
  float fade_ = 1, shift_x_ = 0, shift_y_ = 0;
  Area clip_{-1e5f, -1e5f, 2e5f, 2e5f};
};

}  // namespace gt4::overlay_menu
