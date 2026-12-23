// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: how the menu looks and moves, with the game's real rows. `--pictures <folder>` also writes BMP pictures for a person:
//   every row in both languages, the question, small and wide windows, and the frames of the opening.
// `--film <folder>` writes a short visit to the menu, 30 pictures a second (ffmpeg makes a film of them).
#include "fov_adjust.hpp"
#include "overlay_menu_rows.hpp"
#include "overlay_menu_scene.hpp"
#include "overlay_shapes_painter.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
using namespace gt4::overlay_menu;
using gt4::overlay::Canvas;

int failures = 0;
void check(bool good, const std::string &what) {
  if (good) return;
  ++failures;
  std::fprintf(stderr, "FAILED: %s\n", what.c_str());
}

GameControls controls(Language language, Menu *menu) {
  GameControls all;
  all.resume = [] {};
  all.remember = [](const std::string &, const std::string &) {};
  all.fullscreen = [] { return true; };
  all.set_fullscreen = [](bool) {};
  all.force_strength = [] { return 1.2; };
  all.set_force_strength = [](double) {};
  all.language = [language] { return language; };
  all.set_language = [menu](Language chosen) { menu->set_language(chosen); };
  all.quit = [] {};
  all.performance_display = 2;
  all.analog = gt4::controls::default_controls();
  all.set_analog = [](const std::string &, const std::string &) {};
  all.graphics = gt4::live::Graphics{};
  all.graphics->scale = 3;
  all.set_graphics = [](const gt4::live::Graphics &) {};
  all.has_textures = true;
  all.frame_rate = 60;
  all.set_frame_rate = [](int) {};
  return all;
}

struct Stage {
  Menu menu;
  Scene scene;
  int width, height;
  Buttons buttons = Buttons::xbox;
  Stage(Language language, int w, int h) : menu(game_rows(controls(language, &menu)), language, game_pages()), width(w), height(h) {
    menu.open();
    scene.open();
  }
  void run(int frames) {
    for (int frame = 0; frame < frames; ++frame) scene.draw(menu.view(), buttons, width, height, 1.0f / 60.0f);
  }
};

// Everything shown is inside the window, and the rows that say where they are do not overlap.
void check_layout(const Stage &stage, const std::string &name) {
  const std::vector<gt4::overlay::Shape> &shapes = stage.scene.shapes();
  check(shapes.size() > 60 && shapes.size() < gt4::overlay::kMaxShapes / 2, name + ": a sensible number of shapes, " + std::to_string(shapes.size()));
  for (const gt4::overlay::Shape &shape : shapes) {
    if (shape.kind != static_cast<float>(gt4::overlay::ShapeKind::glyph)) continue;
    if (shape.x + shape.w < shape.clip_left || shape.x > shape.clip_right || shape.y + shape.h < shape.clip_top || shape.y > shape.clip_bottom) continue;
    check(shape.x >= 0 && shape.y >= 0 && shape.x + shape.w <= stage.width && shape.y + shape.h <= stage.height, name + ": no letter outside the window");
  }
  const View view = stage.menu.view();
  int last = -1;
  for (std::size_t row = 0; row < view.items.size(); ++row) {
    const Rect &place = stage.scene.places()[row].row;
    if (view.items[row].selected) check(place.right > place.left, name + ": the selected row is in sight");
    if (place.right <= place.left) continue;
    check(place.top >= last, name + ": the rows follow each other");
    last = place.bottom;
  }
}

void test_layouts() {
  constexpr int kWindows[][2] = {{640, 360}, {800, 600}, {1280, 720}, {1920, 1080}, {2560, 1080}, {3440, 1440}, {3840, 2160}, {1080, 1920}};
  for (const Language language : {Language::en_us, Language::pt_br}) {
    for (const auto &window : kWindows) {
      Stage stage(language, window[0], window[1]);
      stage.buttons = window[0] % 3 == 0 ? Buttons::keyboard : Buttons::playstation;
      const std::string name = std::to_string(window[0]) + "x" + std::to_string(window[1]);
      for (std::size_t page = 0; page < game_pages().size(); ++page) {
        const std::size_t rows = stage.menu.view().items.size();
        for (std::size_t row = 0; row < rows; ++row) {
          stage.run(40);
          check_layout(stage, name + " page " + std::to_string(page) + " row " + std::to_string(row));
          stage.menu.press(Key::down);
        }
        stage.menu.press(Key::next_page);
      }
      check(stage.scene.page_places().size() == game_pages().size(), name + ": a place for every page's name");
      const View busy = stage.menu.busy_view(41, 245);
      for (int frame = 0; frame < 30; ++frame) stage.scene.draw(busy, stage.buttons, stage.width, stage.height, 1.0f / 60.0f);
      check(stage.scene.places().empty() && !stage.scene.shapes().empty(), name + ": the progress stands alone");
    }
  }
}

void test_motion() {
  Stage stage(Language::en_us, 1280, 720);
  stage.run(1);
  const std::size_t first = stage.scene.shapes().size();
  stage.run(60);
  check(stage.scene.shapes().size() > first, "the rows arrive");
  const auto selection = [&] {  // the white bar: the widest shape with the paper's colour
    float top = -1, width = 0;
    for (const gt4::overlay::Shape &shape : stage.scene.shapes())
      if (shape.colour.r > 0.97f && shape.colour.g > 0.97f && shape.colour.a > 0.9f && shape.opacity > 0.9f && shape.w > width && shape.h > 20) {
        width = shape.w;
        top = shape.y;
      }
    return top;
  };
  const float from = selection();
  stage.menu.press(Key::down);
  stage.run(3);
  const float between = selection();
  stage.run(60);
  const float to = selection();
  check(from < between && between < to, "the selection glides to the next row");
  stage.run(1);
  check(selection() == to, "and then rests");

  stage.scene.close();
  int frames = 0;
  while (!stage.scene.gone() && frames < 60) {
    stage.run(1);
    ++frames;
  }
  check(frames > 3 && frames < 15, "closing takes a moment, not a wait: " + std::to_string(frames) + " frames");
  check(stage.scene.shapes().empty(), "nothing is left on the screen");
}

// A soft evening road, in place of the game.
Canvas backdrop(int width, int height) {
  Canvas canvas{width, height, std::vector<float>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3)};
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const float v = static_cast<float>(y) / static_cast<float>(height), u = static_cast<float>(x) / static_cast<float>(width);
      const float sun = std::exp(-((u - 0.7f) * (u - 0.7f) * 14 + (v - 0.42f) * (v - 0.42f) * 40));
      const float ground = std::clamp((v - 0.5f) * 14, 0.0f, 1.0f);
      const float sky[3] = {0.35f + 0.4f * v + 0.5f * sun, 0.42f + 0.25f * v + 0.32f * sun, 0.66f - 0.1f * v}, road[3] = {0.23f + 0.08f * u, 0.24f + 0.08f * u, 0.27f};
      for (std::size_t channel = 0; channel < 3; ++channel)
        canvas.rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 3 + channel] = std::min(sky[channel] + (road[channel] - sky[channel]) * ground, 1.0f);
    }
  }
  return canvas;
}

void write_picture(const std::filesystem::path &path, const Stage &stage) {
  Canvas canvas = backdrop(stage.width, stage.height);
  gt4::overlay::paint(canvas, stage.scene.shapes(), stage.scene.atlas());
  const std::uint32_t stride = (static_cast<std::uint32_t>(canvas.width) * 3 + 3) & ~3u, bytes = stride * static_cast<std::uint32_t>(canvas.height);
  std::vector<std::uint8_t> file(54 + bytes);
  const auto put = [&](std::size_t at, std::uint32_t value) {
    for (std::size_t byte = 0; byte < 4; ++byte) file[at + byte] = static_cast<std::uint8_t>(value >> (8 * byte));
  };
  file[0] = 'B';
  file[1] = 'M';
  put(2, static_cast<std::uint32_t>(file.size()));
  put(10, 54);
  put(14, 40);
  put(18, static_cast<std::uint32_t>(canvas.width));
  put(22, static_cast<std::uint32_t>(-canvas.height));  // from the top
  file[26] = 1;
  file[28] = 24;
  put(34, bytes);
  for (int y = 0; y < canvas.height; ++y)
    for (int x = 0; x < canvas.width; ++x)
      for (std::size_t channel = 0; channel < 3; ++channel) {
        const float value = canvas.rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(canvas.width) + static_cast<std::size_t>(x)) * 3 + (2 - channel)];
        file[54 + static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) * 3 + channel] = static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255));
      }
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(file.data()), static_cast<std::streamsize>(file.size()));
}

void write_pictures(const std::filesystem::path &folder) {
  std::filesystem::create_directories(folder);
  for (const Language language : {Language::pt_br, Language::en_us}) {
    const std::string tag = language == Language::pt_br ? "pt" : "en";
    Stage stage(language, 1600, 900);
    for (std::size_t page = 0; page < game_pages().size(); ++page) {
      for (const View::Item &item : stage.menu.view().items) {
        stage.run(75);
        write_picture(folder / (tag + "-" + item.id + ".bmp"), stage);
        stage.menu.press(Key::down);
      }
      stage.menu.press(Key::next_page);
    }
    stage.menu.press(Key::up);
    stage.menu.press(Key::accept);
    stage.run(40);
    write_picture(folder / (tag + "-question.bmp"), stage);
    for (int frame = 0; frame < 90; ++frame) stage.scene.draw(stage.menu.busy_view(97, 245), stage.buttons, stage.width, stage.height, 1.0f / 60.0f);
    write_picture(folder / (tag + "-progress.bmp"), stage);
  }
  for (const auto &window : {std::pair{640, 360}, std::pair{1024, 768}, std::pair{2560, 1080}}) {
    Stage stage(Language::pt_br, window.first, window.second);
    stage.buttons = Buttons::keyboard;
    for (int down = 0; down < 5; ++down) stage.menu.press(Key::down);
    stage.run(75);
    write_picture(folder / ("window-" + std::to_string(window.first) + ".bmp"), stage);
  }
  Stage opening(Language::pt_br, 1280, 720);
  for (int frame = 0; frame < 24; frame += 4) {
    opening.run(4);
    write_picture(folder / ("opening-" + std::to_string(10 + frame) + ".bmp"), opening);
  }
}

void write_film(const std::filesystem::path &folder) {
  std::filesystem::create_directories(folder);
  Stage stage(Language::pt_br, 1280, 720);
  int picture = 0;
  const auto roll = [&](int pictures) {
    for (int end = picture + pictures; picture < end; ++picture) {
      stage.run(2);
      char name[32];
      std::snprintf(name, sizeof name, "film-%04d.bmp", picture);
      write_picture(folder / name, stage);
    }
  };
  roll(24);
  for (const char *step = "d a d r r r r n r r d a d d a d r r r p d l d"; *step != '\0'; ++step) {
    switch (*step) {
      case 'd': stage.menu.press(Key::down); roll(26); break;
      case 'n': stage.menu.press(Key::next_page); roll(30); break;
      case 'p': stage.menu.press(Key::previous_page); roll(30); break;
      case 'a': stage.menu.press(Key::accept); roll(34); break;
      case 'r': stage.menu.press(Key::right); roll(7); break;
      case 'l': stage.menu.press(Key::left); roll(22); break;
      default: break;
    }
  }
  stage.menu.press(Key::accept);
  roll(22);
  stage.menu.press(Key::back);
  roll(8);
  stage.scene.close();
  roll(8);
}

}  // namespace

int main(int argc, char **argv) {
  gt4::fov_adjust::configure_from_environment();
  test_layouts();
  test_motion();
  if (argc == 3 && std::string(argv[1]) == "--pictures") write_pictures(argv[2]);
  if (argc == 3 && std::string(argv[1]) == "--film") write_film(argv[2]);
  if (failures == 0) std::puts("overlay menu scene: all checks passed");
  return failures == 0 ? 0 : 1;
}
