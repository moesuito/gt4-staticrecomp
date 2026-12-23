// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: draws the menu's View into pixels, on the CPU, only when it changes. Text comes from GDI (Segoe UI, antialiased, any
// character), so this file's implementation is Windows only; nothing here touches the window or the renderer.
#pragma once

#include "overlay_menu.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace gt4::overlay_menu {

struct Rect {
  int left = 0, top = 0, right = 0, bottom = 0;
  bool contains(int x, int y) const { return x >= left && x < right && y >= top && y < bottom; }
};

class Panel {
public:
  // Sized for a window: the panel is centred by the caller and always fits inside it with a margin (down to 640x360).
  Panel(int window_width, int window_height);
  ~Panel();
  Panel(const Panel &) = delete;
  Panel &operator=(const Panel &) = delete;

  int width() const;
  int height() const;
  // 0xAABBGGRR, premultiplied alpha, width() * height(), rows from the top.
  const std::vector<std::uint32_t> &pixels() const;

  // Redraws everything. With more rows than fit, the rows scroll so that the selected one is visible.
  void draw(const View &view);

  // Where the last draw() put things, in panel pixels. An item scrolled out of sight has an empty rectangle.
  struct ItemPlace {
    Rect row, left_arrow, right_arrow;
  };
  const std::vector<ItemPlace> &places() const;

private:
  struct Drawing;
  std::unique_ptr<Drawing> drawing_;
};

}  // namespace gt4::overlay_menu
