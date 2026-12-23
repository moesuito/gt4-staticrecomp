// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: the menu's letters. Windows (GDI) draws each letter once, at the exact size it is shown, into the atlas the renderer
// samples. The faces are the launcher's own, from the executable's resources (native/overlay_menu_fonts.rc).
#pragma once

#include "overlay_shapes.hpp"

#include <memory>
#include <string>
#include <vector>

namespace gt4::overlay {

enum class Face { text, strong, label, title };  // Roboto, Roboto Medium, Roboto Condensed Bold, Michroma

struct TextStyle {
  Face face = Face::text;
  int pixels = 16;       // the size of an em
  float spacing = 0;     // added after each letter, in pixels
};

class TextPainter {
public:
  TextPainter();
  ~TextPainter();
  TextPainter(const TextPainter &) = delete;
  TextPainter &operator=(const TextPainter &) = delete;

  // UTF-8 texts. A letter the face does not have, or that no longer fits in the atlas, is left out.
  float width(const std::string &text, const TextStyle &style);
  // Adds the letters to `shapes`: left edge at x, capital letters centred on y. `model` gives the opacity and the clip.
  void draw(std::vector<Shape> &shapes, const std::string &text, const TextStyle &style, float x, float y, const Colour &colour, const Shape &model);
  std::vector<std::string> wrap(const std::string &text, const TextStyle &style, float width, int lines);

  const Atlas &atlas() const;
  // Forgets every letter: the sizes changed with the window.
  void clear();

private:
  struct Machinery;
  std::unique_ptr<Machinery> machinery_;
};

}  // namespace gt4::overlay
