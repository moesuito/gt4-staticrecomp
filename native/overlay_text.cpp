// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: see overlay_text.hpp.
#include "overlay_text.hpp"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>

namespace gt4::overlay {
namespace {

struct FaceInfo {
  const wchar_t *resource, *family;
  int weight;
};
constexpr FaceInfo kFaces[] = {{L"MENU_FONT_TEXT", L"Roboto", FW_NORMAL},
                               {L"MENU_FONT_STRONG", L"Roboto Medium", FW_MEDIUM},
                               {L"MENU_FONT_LABEL", L"Roboto Condensed", FW_BOLD},
                               {L"MENU_FONT_TITLE", L"Michroma", FW_NORMAL}};

std::wstring wide(const std::string &text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  std::wstring out(static_cast<std::size_t>(std::max(length, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length);
  return out;
}

struct Glyph {
  int u = 0, v = 0, width = 0, height = 0;
  int left = 0, top = 0;  // from the pen on the baseline to the bitmap's top left corner; top is upwards
  float advance = 0;
};

struct Sized {
  HFONT font = nullptr;
  float capital_height = 0;
  std::map<wchar_t, Glyph> glyphs;
  std::map<std::pair<wchar_t, wchar_t>, float> kerning;
};

}  // namespace

struct TextPainter::Machinery {
  HDC dc = CreateCompatibleDC(nullptr);
  std::vector<HANDLE> loaded;
  std::map<std::pair<int, int>, Sized> sizes;  // face, pixels
  Atlas atlas;
  int shelf_x = 1, shelf_y = 1, shelf_height = 0;

  Machinery() {
    for (const FaceInfo &face : kFaces) {
      // 10: RT_RCDATA, whose own macro is not wide here.
      const HRSRC found = FindResourceW(nullptr, face.resource, MAKEINTRESOURCEW(10));
      const HGLOBAL held = found != nullptr ? LoadResource(nullptr, found) : nullptr;
      void *bytes = held != nullptr ? LockResource(held) : nullptr;
      DWORD count = 0;
      if (bytes != nullptr) {
        // Without the resource (a tool that does not carry it) GDI falls back to a system face.
        if (const HANDLE font = AddFontMemResourceEx(bytes, SizeofResource(nullptr, found), nullptr, &count)) loaded.push_back(font);
      }
    }
  }
  ~Machinery() {
    forget();
    for (const HANDLE font : loaded) RemoveFontMemResourceEx(font);
    if (dc != nullptr) DeleteDC(dc);
  }

  void forget() {
    if (dc != nullptr) SelectObject(dc, GetStockObject(SYSTEM_FONT));
    for (auto &[key, sized] : sizes)
      if (sized.font != nullptr) DeleteObject(sized.font);
    sizes.clear();
    std::fill(atlas.texels.begin(), atlas.texels.end(), std::uint8_t{0});
    ++atlas.revision;
    shelf_x = shelf_y = 1;
    shelf_height = 0;
  }

  Sized &sized(const TextStyle &style) {
    const int pixels = std::max(style.pixels, 6);
    Sized &entry = sizes[{static_cast<int>(style.face), pixels}];
    if (entry.font == nullptr) {
      const FaceInfo &face = kFaces[static_cast<int>(style.face)];
      entry.font = CreateFontW(-pixels, 0, 0, 0, face.weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                               ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face.family);
      SelectObject(dc, entry.font);
      GLYPHMETRICS capital{};
      const MAT2 same{{0, 1}, {0, 0}, {0, 0}, {0, 1}};
      entry.capital_height = GetGlyphOutlineW(dc, L'H', GGO_METRICS, &capital, 0, nullptr, &same) != GDI_ERROR
                                 ? static_cast<float>(capital.gmptGlyphOrigin.y) : static_cast<float>(pixels) * 0.7f;
      const DWORD pairs = GetKerningPairsW(dc, 0, nullptr);
      std::vector<KERNINGPAIR> table(pairs);
      if (pairs != 0) GetKerningPairsW(dc, pairs, table.data());
      for (const KERNINGPAIR &pair : table) entry.kerning[{static_cast<wchar_t>(pair.wFirst), static_cast<wchar_t>(pair.wSecond)}] = static_cast<float>(pair.iKernAmount);
    }
    return entry;
  }

  const Glyph &glyph(Sized &entry, wchar_t letter) {
    const auto known = entry.glyphs.find(letter);
    if (known != entry.glyphs.end()) return known->second;
    Glyph &glyph = entry.glyphs[letter];
    SelectObject(dc, entry.font);
    GLYPHMETRICS metrics{};
    const MAT2 same{{0, 1}, {0, 0}, {0, 0}, {0, 1}};
    const DWORD bytes = GetGlyphOutlineW(dc, letter, GGO_GRAY8_BITMAP, &metrics, 0, nullptr, &same);
    if (bytes == GDI_ERROR) return glyph;
    glyph.advance = static_cast<float>(metrics.gmCellIncX);
    if (bytes == 0) return glyph;  // a space
    std::vector<std::uint8_t> grey(bytes);
    if (GetGlyphOutlineW(dc, letter, GGO_GRAY8_BITMAP, &metrics, bytes, grey.data(), &same) == GDI_ERROR) return glyph;
    const int width = static_cast<int>(metrics.gmBlackBoxX), height = static_cast<int>(metrics.gmBlackBoxY);
    if (shelf_x + width + 1 > Atlas::kSize) {
      shelf_x = 1;
      shelf_y += shelf_height + 1;
      shelf_height = 0;
    }
    if (width + 2 > Atlas::kSize || shelf_y + height + 1 > Atlas::kSize) return glyph;
    const int stride = (width + 3) & ~3;
    for (int row = 0; row < height; ++row)
      for (int column = 0; column < width; ++column)
        atlas.texels[static_cast<std::size_t>(shelf_y + row) * Atlas::kSize + static_cast<std::size_t>(shelf_x + column)] =
            static_cast<std::uint8_t>(std::min(255, grey[static_cast<std::size_t>(row) * stride + static_cast<std::size_t>(column)] * 255 / 64));
    glyph.u = shelf_x;
    glyph.v = shelf_y;
    glyph.width = width;
    glyph.height = height;
    glyph.left = metrics.gmptGlyphOrigin.x;
    glyph.top = metrics.gmptGlyphOrigin.y;
    shelf_x += width + 1;
    shelf_height = std::max(shelf_height, height);
    ++atlas.revision;
    return glyph;
  }

  float kern(const Sized &entry, wchar_t before, wchar_t letter) const {
    const auto pair = entry.kerning.find({before, letter});
    return pair == entry.kerning.end() ? 0.0f : pair->second;
  }
};

TextPainter::TextPainter() : machinery_(std::make_unique<Machinery>()) {}
TextPainter::~TextPainter() = default;

const Atlas &TextPainter::atlas() const { return machinery_->atlas; }
void TextPainter::clear() { machinery_->forget(); }

float TextPainter::width(const std::string &text, const TextStyle &style) {
  Sized &entry = machinery_->sized(style);
  float pen = 0;
  wchar_t before = 0;
  for (const wchar_t letter : wide(text)) {
    pen += machinery_->kern(entry, before, letter) + machinery_->glyph(entry, letter).advance + style.spacing;
    before = letter;
  }
  return pen > 0 ? pen - style.spacing : 0;
}

void TextPainter::draw(std::vector<Shape> &shapes, const std::string &text, const TextStyle &style, float x, float y, const Colour &colour, const Shape &model) {
  Sized &entry = machinery_->sized(style);
  const float baseline = std::round(y + entry.capital_height * 0.5f);
  float pen = x;
  wchar_t before = 0;
  for (const wchar_t letter : wide(text)) {
    const Glyph &glyph = machinery_->glyph(entry, letter);
    pen += machinery_->kern(entry, before, letter);
    if (glyph.width != 0) {
      Shape shape = model;
      shape.kind = static_cast<float>(ShapeKind::glyph);
      shape.x = std::round(pen) + static_cast<float>(glyph.left);
      shape.y = baseline - static_cast<float>(glyph.top);
      shape.w = static_cast<float>(glyph.width);
      shape.h = static_cast<float>(glyph.height);
      shape.u = static_cast<float>(glyph.u);
      shape.v = static_cast<float>(glyph.v);
      shape.colour = shape.colour_end = colour;
      shapes.push_back(shape);
    }
    pen += glyph.advance + style.spacing;
    before = letter;
  }
}

std::vector<std::string> TextPainter::wrap(const std::string &text, const TextStyle &style, float limit, int lines) {
  std::vector<std::string> out;
  std::string line;
  std::size_t at = 0;
  while (at < text.size()) {
    const std::size_t end = std::min(text.find(' ', at), text.size());
    const std::string word = text.substr(at, end - at);
    const std::string longer = line.empty() ? word : line + " " + word;
    if (!line.empty() && width(longer, style) > limit) {
      if (static_cast<int>(out.size()) + 1 == lines) {
        line += "\xE2\x80\xA6";  // an ellipsis: the text did not fit
        break;
      }
      out.push_back(line);
      line = word;
    } else {
      line = longer;
    }
    at = end + 1;
  }
  if (!line.empty()) out.push_back(line);
  return out;
}

}  // namespace gt4::overlay
