// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-222: the launcher's Render scale steps, as the game's menu offers them. Header only.
#pragma once

#include <cstdlib>
#include <vector>

namespace gt4::overlay_menu {

struct RenderScale {
  int percent = 0;     // the launcher's step, "render_scale"; 0: not one of them
  int multiplier = 1;  // GT4_HW_SCALE
};

// GT4_MENU_RENDER_SCALES="50:2,75:3,100:4,150:6": percent and multiplier, both rising. Two steps with the same multiplier look the
// same, so only the one closest to 100 stays. Empty for a text that is not that.
inline std::vector<RenderScale> parse_render_scales(const char *text) {
  std::vector<RenderScale> scales;
  while (text != nullptr && *text != '\0') {
    char *end = nullptr;
    RenderScale scale;
    scale.percent = static_cast<int>(std::strtol(text, &end, 10));
    if (end == text || *end != ':') return {};
    const char *second = end + 1;
    scale.multiplier = static_cast<int>(std::strtol(second, &end, 10));
    if (end == second || (*end != ',' && *end != '\0') || scale.percent < 1 || scale.multiplier < 1 || scale.multiplier > 12) return {};
    if (scales.empty() || scale.multiplier > scales.back().multiplier) scales.push_back(scale);
    else if (scale.multiplier < scales.back().multiplier) return {};
    else if (std::abs(scale.percent - 100) < std::abs(scales.back().percent - 100)) scales.back() = scale;
    text = *end == ',' ? end + 1 : end;
  }
  return scales;
}

}  // namespace gt4::overlay_menu
