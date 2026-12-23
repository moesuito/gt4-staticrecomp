// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: draws the menu's View into a premultiplied 0xAABBGGRR buffer. Shapes are computed per pixel with a signed distance
// and anti-aliased. Text is drawn by GDI into a scratch DIB, white on black with ClearType off, and the grey level is used as
// coverage: GDI writes no alpha, so the colour is blended in here.
#include "overlay_menu_panel.hpp"

#define NOMINMAX  // std::min and std::max are used below; the Windows macros would replace them
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace gt4::overlay_menu {
namespace {

constexpr int kMaxVisibleRows = 8;   // more rows than this scroll
constexpr int kHelpLines = 3;        // the selected row's help is wrapped to this many lines
constexpr int kQuestionLines = 3;
constexpr float kPanelOpacity = 0.88f;
constexpr float kQuestionDarken = 0.55f;  // how far the panel dims behind a question
constexpr wchar_t kEllipsis = L'\u2026';
constexpr wchar_t kFontFace[] = L"Segoe UI";

struct Rgb {
  int r, g, b;
};

constexpr Rgb rgb(std::uint32_t hex) {
  return Rgb{static_cast<int>((hex >> 16) & 0xFFu), static_cast<int>((hex >> 8) & 0xFFu), static_cast<int>(hex & 0xFFu)};
}

constexpr Rgb kPanelFill = rgb(0x10141C);
constexpr Rgb kBorder = rgb(0x2A3345);
constexpr Rgb kAccent = rgb(0xF5A524);
constexpr Rgb kAccentText = rgb(0x10141C);
constexpr Rgb kText = rgb(0xF2F5FA);
constexpr Rgb kTextDim = rgb(0x8A93A3);
constexpr Rgb kHelp = rgb(0xA9B2C0);
constexpr Rgb kHint = rgb(0x7F8898);
constexpr Rgb kBar = rgb(0x1F2838);
constexpr Rgb kTrackOff = rgb(0x3A4456);
constexpr Rgb kArrowOn = rgb(0xE6EBF2);
constexpr Rgb kArrowOff = rgb(0x3A4456);
constexpr Rgb kKnob = rgb(0xD0D6E0);
constexpr Rgb kButton = rgb(0x2A3345);
constexpr Rgb kQuestionFill = rgb(0x1A2130);

// Every size is worked out from one unit: window height / 1080. Text is never below 12 px.
struct Layout {
  int width = 0, height = 0;
  int corner = 0, border = 0, pad = 0;
  int title_px = 0, title_h = 0;
  int accent_y = 0, accent_h = 0, accent_w = 0;
  int rows_gap = 0;
  int row_px = 0, row_h = 0, row_gap = 0, pitch = 0, visible = 0;
  int inset = 0, bar_radius = 0, stripe_w = 0, label_gap = 0, arrow_w = 0, arrow_h = 0, arrow_gap = 0, value_gap = 0;
  int track_w = 0, track_h = 0, knob_r = 0;
  int zone_w = 0;
  int switch_w = 0, switch_h = 0, switch_knob_r = 0;
  int list_top = 0, list_bottom = 0;
  int sep_gap = 0, sep_h = 0, help_gap = 0, help_px = 0, help_line_h = 0, help_h = 0, sep_y = 0, help_top = 0;
  int hint_gap = 0, hint_px = 0, hint_h = 0, hint_top = 0;
  int question_px = 0, question_line_h = 0, question_pad = 0, question_gap = 0;
  int button_px = 0, button_h = 0, button_gap = 0, box_radius = 0;
};

Layout make_layout(int window_width, int window_height) {
  const double unit = std::max(1, window_height) / 1080.0;
  const auto dim = [unit](double at_1080) { return std::max(1, static_cast<int>(std::lround(at_1080 * unit))); };
  const auto text_px = [unit](double at_1080) { return std::max(12, static_cast<int>(std::lround(at_1080 * unit))); };
  Layout l;

  // 44% of the width, never wider than 62% of the height in 16:9. The height follows from the rows that fit.
  const double width_limit = std::min(0.44 * window_width, 0.62 * window_height * 16.0 / 9.0);
  l.width = std::max(64, static_cast<int>(std::lround(width_limit)));
  l.corner = dim(22);
  l.border = std::max(1, dim(2));
  l.pad = std::max(8, dim(30));

  l.title_px = text_px(34);
  l.title_h = static_cast<int>(std::lround(l.title_px * 1.4));
  l.accent_h = std::max(2, dim(4));
  l.accent_w = std::max(24, dim(72));

  l.rows_gap = std::max(8, dim(20));
  l.row_px = text_px(24);
  l.row_h = std::max(dim(56), static_cast<int>(std::lround(l.row_px * 2.2)));  // room for the text at 12 px too
  l.row_gap = std::max(2, dim(6));
  l.pitch = l.row_h + l.row_gap;
  l.inset = std::max(6, dim(20));
  l.bar_radius = std::max(3, dim(10));
  l.stripe_w = std::max(2, dim(4));
  l.label_gap = std::max(6, dim(14));
  l.arrow_w = std::max(6, dim(12));
  l.arrow_h = std::max(8, dim(16));
  l.arrow_gap = std::max(3, dim(10));
  l.value_gap = std::max(3, dim(10));
  l.track_w = std::max(24, dim(120));
  l.track_h = std::max(2, dim(4));
  l.knob_r = std::max(3, dim(8));
  l.switch_w = std::max(12, dim(56));
  l.switch_h = std::max(8, dim(30));
  l.switch_knob_r = std::max(2, l.switch_h / 2 - std::max(1, l.switch_h / 8));

  // Every row keeps its value in one zone on the right, so the labels line up whatever the values are.
  const int slider_width = l.track_w + l.value_gap + dim(110);
  const int choice_width = dim(200);
  l.zone_w = 2 * (l.arrow_w + l.arrow_gap) + std::max(slider_width, choice_width);

  l.sep_gap = dim(16);
  l.sep_h = std::max(1, dim(2));
  l.help_gap = dim(14);
  l.help_px = text_px(20);
  l.help_line_h = static_cast<int>(std::lround(l.help_px * 1.35));
  l.help_h = kHelpLines * l.help_line_h;
  l.hint_gap = dim(18);
  l.hint_px = text_px(18);
  l.hint_h = static_cast<int>(std::lround(l.hint_px * 1.4));

  l.question_px = text_px(26);
  l.question_line_h = static_cast<int>(std::lround(l.question_px * 1.35));
  l.question_pad = std::max(8, dim(28));
  l.question_gap = std::max(6, dim(20));
  l.button_px = text_px(24);
  l.button_h = std::max(dim(52), static_cast<int>(std::lround(l.button_px * 2.0)));
  l.button_gap = std::max(6, dim(16));
  l.box_radius = std::max(4, dim(16));

  // The panel's height: the fixed parts, plus as many rows as fit in 86% of the window, at most kMaxVisibleRows.
  const int fixed_height = l.pad + l.title_h + std::max(4, dim(8)) + l.accent_h + l.rows_gap + l.sep_gap + l.sep_h + l.help_gap +
                           l.help_h + l.hint_gap + l.hint_h + l.pad;
  const int max_height = static_cast<int>(std::floor(0.86 * window_height));
  const int fitting_rows = (max_height - fixed_height + l.row_gap) / l.pitch;
  l.visible = std::clamp(fitting_rows, 1, kMaxVisibleRows);
  l.height = fixed_height + l.visible * l.pitch - l.row_gap;

  l.accent_y = l.pad + l.title_h + std::max(4, dim(8));
  l.list_top = l.accent_y + l.accent_h + l.rows_gap;
  l.list_bottom = l.list_top + l.visible * l.pitch - l.row_gap;
  l.sep_y = l.list_bottom + l.sep_gap;
  l.help_top = l.sep_y + l.sep_h + l.help_gap;
  l.hint_top = l.help_top + l.help_h + l.hint_gap;
  return l;
}

std::wstring to_wide(const std::string &utf8) {
  if (utf8.empty()) return {};
  const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (needed <= 0) return {};
  std::wstring out(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
  return out;
}

bool is_high_surrogate(wchar_t ch) {
  return ch >= 0xD800 && ch <= 0xDBFF;
}

// Drops trailing spaces, and a high surrogate left alone at the end, before an ellipsis is added.
std::wstring trim_end(std::wstring text) {
  while (!text.empty() && (text.back() == L' ' || is_high_surrogate(text.back()))) text.pop_back();
  return text;
}

// Canvas: a premultiplied 0xAABBGGRR buffer. Channel shifts: red 0, green 8, blue 16, alpha 24.
struct Canvas {
  std::uint32_t *pixels;
  int width, height;

  // Source-over with a straight colour. The result stays premultiplied: no channel is above alpha.
  void blend(int x, int y, Rgb color, float alpha) {
    if (alpha <= 0.f || x < 0 || y < 0 || x >= width || y >= height) return;
    const float a = std::min(alpha, 1.f);
    std::uint32_t &dst = pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
    const auto dst_channel = [&dst](int shift) { return static_cast<float>((dst >> shift) & 0xFFu) / 255.f; };
    const float out_alpha = a + dst_channel(24) * (1.f - a);
    const int alpha_byte = to_byte(out_alpha);
    std::uint32_t out = static_cast<std::uint32_t>(alpha_byte) << 24;
    const int colors[3] = {color.r, color.g, color.b};
    for (int i = 0; i < 3; ++i) {
      const float source = static_cast<float>(colors[i]) / 255.f * a;  // premultiplied source
      const int channel = std::min(to_byte(source + dst_channel(8 * i) * (1.f - a)), alpha_byte);
      out |= static_cast<std::uint32_t>(channel) << (8 * i);
    }
    dst = out;
  }

  static int to_byte(float unit) { return std::clamp(static_cast<int>(std::lround(unit * 255.f)), 0, 255); }
};

// Positive outside a shape, negative inside; one pixel of anti-aliasing.
float coverage(float distance) {
  return std::clamp(0.5f - distance, 0.f, 1.f);
}

float box_distance(float x, float y, float left, float top, float right, float bottom, float radius) {
  const float half_w = (right - left) * 0.5f;
  const float half_h = (bottom - top) * 0.5f;
  const float r = std::clamp(radius, 0.f, std::min(half_w, half_h));
  const float qx = std::fabs(x - (left + right) * 0.5f) - (half_w - r);
  const float qy = std::fabs(y - (top + bottom) * 0.5f) - (half_h - r);
  const float ox = std::max(qx, 0.f);
  const float oy = std::max(qy, 0.f);
  return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - r;
}

float circle_distance(float x, float y, float cx, float cy, float radius) {
  const float dx = x - cx;
  const float dy = y - cy;
  return std::sqrt(dx * dx + dy * dy) - radius;
}

struct Triangle {
  float x[3], y[3];
};

// The largest signed distance to the three edges: exact enough for one pixel of anti-aliasing on a convex shape.
float triangle_distance(const Triangle &t, float x, float y) {
  const float area = (t.x[1] - t.x[0]) * (t.y[2] - t.y[0]) - (t.y[1] - t.y[0]) * (t.x[2] - t.x[0]);
  const float sign = area > 0.f ? -1.f : 1.f;  // makes the inside negative whatever the winding
  float worst = -1e30f;
  for (int i = 0; i < 3; ++i) {
    const int j = (i + 1) % 3;
    const float ex = t.x[j] - t.x[i];
    const float ey = t.y[j] - t.y[i];
    const float length = std::sqrt(ex * ex + ey * ey);
    if (length <= 0.f) continue;
    const float cross = ex * (y - t.y[i]) - ey * (x - t.x[i]);
    worst = std::max(worst, sign * cross / length);
  }
  return worst;
}

// Fills the pixels of `area` (plus one pixel of edge) whose distance is inside the shape.
template <typename Distance>
void fill_shape(Canvas &canvas, Rect area, Rgb color, float alpha, Distance distance) {
  const int x0 = std::max(area.left - 1, 0), x1 = std::min(area.right + 1, canvas.width);
  const int y0 = std::max(area.top - 1, 0), y1 = std::min(area.bottom + 1, canvas.height);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      const float cov = coverage(distance(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f));
      if (cov > 0.f) canvas.blend(x, y, color, alpha * cov);
    }
  }
}

void fill_rounded(Canvas &canvas, Rect area, float radius, Rgb color, float alpha = 1.f) {
  const float left = static_cast<float>(area.left), top = static_cast<float>(area.top);
  const float right = static_cast<float>(area.right), bottom = static_cast<float>(area.bottom);
  fill_shape(canvas, area, color, alpha, [=](float x, float y) { return box_distance(x, y, left, top, right, bottom, radius); });
}

void fill_circle(Canvas &canvas, float cx, float cy, float radius, Rgb color) {
  const Rect area{static_cast<int>(cx - radius), static_cast<int>(cy - radius), static_cast<int>(cx + radius) + 1,
                  static_cast<int>(cy + radius) + 1};
  fill_shape(canvas, area, color, 1.f, [=](float x, float y) { return circle_distance(x, y, cx, cy, radius); });
}

void fill_triangle(Canvas &canvas, const Triangle &t, Rgb color) {
  const float min_x = std::min({t.x[0], t.x[1], t.x[2]}), max_x = std::max({t.x[0], t.x[1], t.x[2]});
  const float min_y = std::min({t.y[0], t.y[1], t.y[2]}), max_y = std::max({t.y[0], t.y[1], t.y[2]});
  const Rect area{static_cast<int>(min_x), static_cast<int>(min_y), static_cast<int>(max_x) + 1, static_cast<int>(max_y) + 1};
  fill_shape(canvas, area, color, 1.f, [&t](float x, float y) { return triangle_distance(t, x, y); });
}

// A rounded box with a border of `border` pixels. The border is drawn opaque; the fill uses `fill_alpha`.
void bordered_box(Canvas &canvas, Rect box, float radius, int border, Rgb border_color, Rgb fill, float fill_alpha) {
  const float left = static_cast<float>(box.left), top = static_cast<float>(box.top);
  const float right = static_cast<float>(box.right), bottom = static_cast<float>(box.bottom);
  const float b = static_cast<float>(border);
  const float inner_radius = std::max(0.f, radius - b);
  const int x0 = std::max(box.left, 0), x1 = std::min(box.right, canvas.width);
  const int y0 = std::max(box.top, 0), y1 = std::min(box.bottom, canvas.height);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
      const float outer = coverage(box_distance(px, py, left, top, right, bottom, radius));
      const float inner = border > 0 ? coverage(box_distance(px, py, left + b, top + b, right - b, bottom - b, inner_radius)) : outer;
      const float ring = std::max(0.f, outer - inner);
      if (ring > 0.f) canvas.blend(x, y, border_color, ring);
      if (inner > 0.f) canvas.blend(x, y, fill, fill_alpha * inner);
    }
  }
}

}  // namespace

// The GDI side: fonts, the scratch DIB and the text helpers. Only what the panel needs is here.
struct Panel::Drawing {
  Drawing(int window_width, int window_height);
  ~Drawing();
  Drawing(const Drawing &) = delete;
  Drawing &operator=(const Drawing &) = delete;

  void paint(const View &view);

  Layout layout;
  int width, height;
  std::vector<std::uint32_t> pixels;
  std::vector<Panel::ItemPlace> places;

  HDC dc = nullptr;
  HBITMAP bitmap = nullptr;
  HGDIOBJ old_bitmap = nullptr;
  std::uint32_t *scratch = nullptr;  // the text DIB, top-down BGRA
  HFONT title_font = nullptr, row_font = nullptr, help_font = nullptr, hint_font = nullptr, question_font = nullptr, button_font = nullptr;

private:
  void release();
  Canvas canvas() { return Canvas{pixels.data(), width, height}; }
  int measure(const std::wstring &line, HFONT font);
  std::wstring fit(const std::wstring &line, HFONT font, int max_width);
  std::vector<std::wstring> wrap(const std::wstring &line, HFONT font, int max_width, int max_lines);
  void text(const std::wstring &line, HFONT font, Rect area, Rgb color, UINT alignment);
  void paint_row(Canvas &c, const View::Item &item, Rect row, Panel::ItemPlace &place);
  void paint_switch(Canvas &c, Rect area, bool on);
  void paint_question(Canvas &c, const View::Question &question);
  void paint_button(Canvas &c, Rect area, const std::string &label, bool selected);
};

namespace {

HFONT make_font(int pixels, int weight) {
  return CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                     ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, kFontFace);
}

}  // namespace

Panel::Drawing::Drawing(int window_width, int window_height) : layout(make_layout(window_width, window_height)) {
  width = layout.width;
  height = layout.height;
  pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0u);
  dc = CreateCompatibleDC(nullptr);
  if (dc == nullptr) throw std::runtime_error("overlay menu: no device context for the panel");

  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof info.bmiHeader;
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;  // top-down
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void *bits = nullptr;
  bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (bitmap == nullptr || bits == nullptr) {
    release();
    throw std::runtime_error("overlay menu: no bitmap for the panel text");
  }
  old_bitmap = SelectObject(dc, bitmap);
  scratch = static_cast<std::uint32_t *>(bits);

  title_font = make_font(layout.title_px, FW_SEMIBOLD);
  row_font = make_font(layout.row_px, FW_NORMAL);
  help_font = make_font(layout.help_px, FW_NORMAL);
  hint_font = make_font(layout.hint_px, FW_NORMAL);
  question_font = make_font(layout.question_px, FW_NORMAL);
  button_font = make_font(layout.button_px, FW_SEMIBOLD);
}

Panel::Drawing::~Drawing() {
  release();
}

// Why: the font is taken out of the DC before it is deleted; a font still selected in a DC cannot be deleted.
void Panel::Drawing::release() {
  if (dc != nullptr) {
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    if (bitmap != nullptr) {
      SelectObject(dc, old_bitmap);
      DeleteObject(bitmap);
    }
    DeleteDC(dc);
  }
  for (HFONT font : {title_font, row_font, help_font, hint_font, question_font, button_font}) {
    if (font != nullptr) DeleteObject(font);
  }
  dc = nullptr;
  bitmap = nullptr;
  old_bitmap = nullptr;
  scratch = nullptr;
  title_font = row_font = help_font = hint_font = question_font = button_font = nullptr;
}

int Panel::Drawing::measure(const std::wstring &line, HFONT font) {
  if (line.empty() || dc == nullptr) return 0;
  SelectObject(dc, font);
  SIZE size{};
  if (!GetTextExtentPoint32W(dc, line.c_str(), static_cast<int>(line.size()), &size)) return 0;
  return static_cast<int>(size.cx);
}

// The longest prefix that fits with an ellipsis after it; empty when not even the ellipsis fits.
std::wstring Panel::Drawing::fit(const std::wstring &line, HFONT font, int max_width) {
  if (max_width <= 0) return {};
  if (measure(line, font) <= max_width) return line;
  const std::wstring ellipsis(1, kEllipsis);
  if (measure(ellipsis, font) > max_width) return {};
  std::size_t low = 0, high = line.size();
  while (low < high) {
    const std::size_t mid = (low + high + 1) / 2;
    if (measure(trim_end(line.substr(0, mid)) + ellipsis, font) <= max_width) {
      low = mid;
    } else {
      high = mid - 1;
    }
  }
  return trim_end(line.substr(0, low)) + ellipsis;
}

// Word wrap to at most `max_lines`. A word wider than the line is broken; the last line ends with an ellipsis when text is left over.
std::vector<std::wstring> Panel::Drawing::wrap(const std::wstring &line, HFONT font, int max_width, int max_lines) {
  std::vector<std::wstring> lines;
  if (max_width <= 0 || max_lines <= 0) return lines;

  std::vector<std::wstring> words;
  std::wstring word;
  for (const wchar_t ch : line) {
    if (ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n') {
      if (!word.empty()) words.push_back(word);
      word.clear();
    } else {
      word.push_back(ch);
    }
  }
  if (!word.empty()) words.push_back(word);

  std::wstring current;
  for (const std::wstring &next : words) {
    const std::wstring candidate = current.empty() ? next : current + L' ' + next;
    if (measure(candidate, font) <= max_width) {
      current = candidate;
      continue;
    }
    if (!current.empty()) lines.push_back(current);
    std::wstring rest = next;
    while (rest.size() > 1 && measure(rest, font) > max_width) {
      std::size_t count = 1;  // the longest prefix that fits, at least one character
      while (count < rest.size() && measure(rest.substr(0, count + 1), font) <= max_width) ++count;
      lines.push_back(rest.substr(0, count));
      rest.erase(0, count);
    }
    current = rest;
  }
  if (!current.empty()) lines.push_back(current);

  if (lines.size() > static_cast<std::size_t>(max_lines)) {
    std::wstring tail;
    for (std::size_t i = static_cast<std::size_t>(max_lines) - 1; i < lines.size(); ++i) {
      if (!tail.empty()) tail += L' ';
      tail += lines[i];
    }
    lines.resize(static_cast<std::size_t>(max_lines));
    lines.back() = fit(tail, font, max_width);
  }
  return lines;
}

// Draws one line of text, fitted to `area`, in `color`. Coverage comes from the scratch DIB's grey level.
void Panel::Drawing::text(const std::wstring &line, HFONT font, Rect area, Rgb color, UINT alignment) {
  area.left = std::max(area.left, 0);
  area.top = std::max(area.top, 0);
  area.right = std::min(area.right, width);
  area.bottom = std::min(area.bottom, height);
  if (scratch == nullptr || area.right <= area.left || area.bottom <= area.top) return;
  const std::wstring shown = fit(line, font, area.right - area.left);
  if (shown.empty()) return;

  RECT rect{area.left, area.top, area.right, area.bottom};
  FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
  SelectObject(dc, font);
  SetTextColor(dc, RGB(255, 255, 255));
  SetBkMode(dc, TRANSPARENT);
  DrawTextW(dc, shown.c_str(), static_cast<int>(shown.size()), &rect, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | alignment);
  GdiFlush();

  Canvas c = canvas();
  for (int y = area.top; y < area.bottom; ++y) {
    for (int x = area.left; x < area.right; ++x) {
      const std::uint32_t grey = (scratch[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] >> 8) & 0xFFu;
      if (grey > 0) c.blend(x, y, color, static_cast<float>(grey) / 255.f);
    }
  }
}

void Panel::Drawing::paint_switch(Canvas &c, Rect area, bool on) {
  fill_rounded(c, area, static_cast<float>(area.bottom - area.top) * 0.5f, on ? kAccent : kTrackOff);
  const float radius = static_cast<float>(area.bottom - area.top) * 0.5f;
  const float cy = static_cast<float>(area.top) + radius;
  const float cx = on ? static_cast<float>(area.right) - radius : static_cast<float>(area.left) + radius;
  fill_circle(c, cx, cy, static_cast<float>(layout.switch_knob_r), kText);
}

void Panel::Drawing::paint_button(Canvas &c, Rect area, const std::string &label, bool selected) {
  fill_rounded(c, area, static_cast<float>(area.bottom - area.top) * 0.5f, selected ? kAccent : kButton);
  text(to_wide(label), button_font, area, selected ? kAccentText : kText, DT_CENTER);
}

void Panel::Drawing::paint_question(Canvas &c, const View::Question &question) {
  // The panel dims behind the question. Only the channels change, so the buffer stays premultiplied.
  for (std::uint32_t &pixel : pixels) {
    if (pixel == 0) continue;
    std::uint32_t out = pixel & 0xFF000000u;
    for (int shift = 0; shift < 24; shift += 8) {
      const float channel = static_cast<float>((pixel >> shift) & 0xFFu);
      out |= static_cast<std::uint32_t>(std::lround(channel * (1.f - kQuestionDarken))) << shift;
    }
    pixel = out;
  }

  const int inner = layout.question_pad;
  const int box_width = width * 4 / 5;
  const std::vector<std::wstring> lines = wrap(to_wide(question.text), question_font, box_width - 2 * inner, kQuestionLines);
  const int text_height = static_cast<int>(lines.size()) * layout.question_line_h;
  const int box_height = inner + text_height + layout.question_gap + layout.button_h + inner;
  const Rect box{(width - box_width) / 2, (height - box_height) / 2, (width - box_width) / 2 + box_width,
                 (height - box_height) / 2 + box_height};
  bordered_box(c, box, static_cast<float>(layout.box_radius), layout.border, kBorder, kQuestionFill, 0.98f);

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const int top = box.top + inner + static_cast<int>(i) * layout.question_line_h;
    text(lines[i], question_font, Rect{box.left + inner, top, box.right - inner, top + layout.question_line_h}, kText, DT_CENTER);
  }

  const int button_top = box.top + inner + text_height + layout.question_gap;
  const int button_width = (box_width - 2 * inner - layout.button_gap) / 2;
  const Rect yes{box.left + inner, button_top, box.left + inner + button_width, button_top + layout.button_h};
  const Rect no{yes.right + layout.button_gap, button_top, box.right - inner, button_top + layout.button_h};
  paint_button(c, yes, question.yes, question.yes_selected);
  paint_button(c, no, question.no, !question.yes_selected);
}

void Panel::Drawing::paint_row(Canvas &c, const View::Item &item, Rect row, Panel::ItemPlace &place) {
  place.row = row;
  const int zone_right = row.right - layout.inset;
  const int zone_left = zone_right - layout.zone_w;
  const int center_y = (row.top + row.bottom) / 2;
  const bool has_zone = item.kind != RowKind::action;
  const Rgb main = item.selected ? kText : kTextDim;

  if (item.selected) {
    fill_rounded(c, row, static_cast<float>(layout.bar_radius), kBar, 0.92f);
    fill_rounded(c, Rect{row.left, row.top + layout.bar_radius, row.left + layout.stripe_w, row.bottom - layout.bar_radius},
                 static_cast<float>(layout.stripe_w) * 0.5f, kAccent);
  }

  const int label_left = row.left + layout.inset;
  const int label_right = has_zone ? zone_left - layout.label_gap : row.right - layout.inset;
  text(to_wide(item.label), row_font, Rect{label_left, row.top, label_right, row.bottom}, main, DT_LEFT);

  switch (item.kind) {
    case RowKind::toggle: {
      const int switch_top = center_y - layout.switch_h / 2;
      const Rect switch_area{zone_right - layout.switch_w, switch_top, zone_right, switch_top + layout.switch_h};
      paint_switch(c, switch_area, item.on);
      text(to_wide(item.value), row_font, Rect{zone_left, row.top, switch_area.left - layout.label_gap, row.bottom}, main, DT_RIGHT);
      break;
    }
    case RowKind::choice:
    case RowKind::slider: {
      const int text_left = zone_left + layout.arrow_w + layout.arrow_gap;
      const int text_right = zone_right - layout.arrow_w - layout.arrow_gap;
      // The places are the arrows' click areas: each is the arrow plus the gap beside it, at the full height of the row.
      place.left_arrow = Rect{zone_left, row.top, text_left, row.bottom};
      place.right_arrow = Rect{text_right, row.top, zone_right, row.bottom};
      if (item.selected) {
        const float top = static_cast<float>(center_y - layout.arrow_h / 2);
        const float bottom = static_cast<float>(center_y + layout.arrow_h / 2);
        const float left = static_cast<float>(zone_left), right = static_cast<float>(zone_right);
        const float half_w = static_cast<float>(layout.arrow_w);
        const float mid_y = static_cast<float>(center_y);
        const Rgb left_color = item.can_go_left ? kArrowOn : kArrowOff;
        const Rgb right_color = item.can_go_right ? kArrowOn : kArrowOff;
        fill_triangle(c, Triangle{{left + half_w, left + half_w, left}, {top, bottom, mid_y}}, left_color);
        fill_triangle(c, Triangle{{right - half_w, right - half_w, right}, {top, bottom, mid_y}}, right_color);
      }
      if (item.kind == RowKind::choice) {
        text(to_wide(item.value), row_font, Rect{text_left, row.top, text_right, row.bottom}, main, DT_CENTER);
        break;
      }
      const float fraction = static_cast<float>(std::clamp(item.fraction, 0.0, 1.0));
      const Rect track{text_left, center_y - layout.track_h / 2, text_left + layout.track_w, center_y - layout.track_h / 2 + layout.track_h};
      fill_rounded(c, track, static_cast<float>(layout.track_h) * 0.5f, kTrackOff);
      const int filled = static_cast<int>(std::lround(fraction * static_cast<float>(layout.track_w)));
      if (filled > 0) {
        fill_rounded(c, Rect{track.left, track.top, track.left + filled, track.bottom}, static_cast<float>(layout.track_h) * 0.5f, kAccent);
      }
      fill_circle(c, static_cast<float>(track.left + filled), static_cast<float>(center_y), static_cast<float>(layout.knob_r), kKnob);
      const int value_left = track.right + layout.value_gap;
      text(to_wide(item.value), row_font, Rect{value_left, row.top, text_right, row.bottom}, main, DT_LEFT);
      break;
    }
    case RowKind::action:
      break;
  }
}

void Panel::Drawing::paint(const View &view) {
  std::fill(pixels.begin(), pixels.end(), 0u);
  Canvas c = canvas();
  bordered_box(c, Rect{0, 0, width, height}, static_cast<float>(layout.corner), layout.border, kBorder, kPanelFill, kPanelOpacity);

  text(to_wide(view.title), title_font, Rect{layout.pad, layout.pad, width - layout.pad, layout.pad + layout.title_h}, kText, DT_LEFT);
  fill_rounded(c, Rect{layout.pad, layout.accent_y, layout.pad + layout.accent_w, layout.accent_y + layout.accent_h},
               static_cast<float>(layout.accent_h) * 0.5f, kAccent);

  // The rows scroll so the selected one is in view: it is kept on the bottom line once it passes the last visible row.
  const int count = static_cast<int>(view.items.size());
  const int visible = std::min(layout.visible, count);
  int first = 0;
  if (count > visible) {
    int selected = 0;
    for (int i = 0; i < count; ++i) {
      if (view.items[static_cast<std::size_t>(i)].selected) {
        selected = i;
        break;
      }
    }
    first = std::clamp(selected - visible + 1, 0, count - visible);
  }
  places.assign(view.items.size(), Panel::ItemPlace{});
  for (int slot = 0; slot < visible; ++slot) {
    const int index = first + slot;
    const int top = layout.list_top + slot * layout.pitch;
    paint_row(c, view.items[static_cast<std::size_t>(index)], Rect{layout.pad, top, width - layout.pad, top + layout.row_h},
              places[static_cast<std::size_t>(index)]);
  }
  // Small marks when rows are out of sight above or below.
  const int mark_x = width / 2;
  const float mark = static_cast<float>(layout.arrow_h) * 0.5f;
  if (first > 0) {
    const float y = static_cast<float>(layout.list_top - layout.rows_gap / 2);
    const float fx = static_cast<float>(mark_x);
    fill_triangle(c, Triangle{{fx - mark, fx + mark, fx}, {y + mark, y + mark, y - mark}}, kTextDim);
  }
  if (first + visible < count) {
    const float y = static_cast<float>(layout.list_bottom + layout.sep_gap / 2);
    const float fx = static_cast<float>(mark_x);
    fill_triangle(c, Triangle{{fx - mark, fx + mark, fx}, {y - mark, y - mark, y + mark}}, kTextDim);
  }

  fill_rounded(c, Rect{layout.pad, layout.sep_y, width - layout.pad, layout.sep_y + layout.sep_h}, 0.f, kBorder);

  // The help of the selected row: at most three lines, so the panel keeps its size.
  const std::vector<std::wstring> help_lines = wrap(to_wide(view.help), help_font, width - 2 * layout.pad, kHelpLines);
  for (std::size_t i = 0; i < help_lines.size(); ++i) {
    const int top = layout.help_top + static_cast<int>(i) * layout.help_line_h;
    text(help_lines[i], help_font, Rect{layout.pad, top, width - layout.pad, top + layout.help_line_h}, kHelp, DT_LEFT);
  }

  text(to_wide(view.hints), hint_font, Rect{layout.pad, layout.hint_top, width - layout.pad, layout.hint_top + layout.hint_h}, kHint, DT_LEFT);

  if (view.question) paint_question(c, *view.question);
}

Panel::Panel(int window_width, int window_height) : drawing_(std::make_unique<Drawing>(window_width, window_height)) {}

Panel::~Panel() = default;

int Panel::width() const {
  return drawing_->width;
}

int Panel::height() const {
  return drawing_->height;
}

const std::vector<std::uint32_t> &Panel::pixels() const {
  return drawing_->pixels;
}

void Panel::draw(const View &view) {
  drawing_->paint(view);
}

const std::vector<Panel::ItemPlace> &Panel::places() const {
  return drawing_->places;
}

}  // namespace gt4::overlay_menu
