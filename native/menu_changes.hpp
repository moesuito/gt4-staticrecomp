// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: game-changes.toml, what the player changed in the game's own menu (native/overlay_menu_host.hpp). The game writes it; the
// launcher merges it into its settings when the game ends or at its next start, and deletes it (gt4l-core/src/game_changes.rs). A
// direct start of the game reads it over game.ini, since no launcher ran in between. Header only.
#pragma once

#include <map>
#include <string>
#include <string_view>

namespace gt4::menu_changes {

inline constexpr const char *kFileName = "game-changes.toml";
inline constexpr const char *kPathVariable = "GT4_SETTINGS_FEEDBACK";

using Changes = std::map<std::string, std::string>;  // the launcher's setting id, its stored value

// Ids and values are the launcher's own words (letters, digits, '_', '.'), so nothing needs escaping.
inline std::string to_text(const Changes &changes) {
  std::string text = "# Written by the game's own menu; the launcher merges it into its settings and deletes it.\nversion = 1\n\n[changes]\n";
  for (const auto &[id, value] : changes) text += id + " = \"" + value + "\"\n";
  return text;
}

// Reads what to_text() writes. Anything else in the file is ignored, and all of it when the version is not 1.
inline Changes from_text(std::string_view text) {
  Changes changes;
  bool known_version = false, in_changes = false;
  while (!text.empty()) {
    const std::size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line == "version = 1") known_version = true;
    if (!line.empty() && line.front() == '[') in_changes = line == "[changes]";
    const std::size_t equals = line.find(" = \"");
    if (!in_changes || equals == std::string_view::npos || equals == 0 || line.size() < equals + 5 || line.back() != '"') continue;
    changes[std::string(line.substr(0, equals))] = std::string(line.substr(equals + 4, line.size() - equals - 5));
  }
  return known_version ? changes : Changes{};
}

}  // namespace gt4::menu_changes
