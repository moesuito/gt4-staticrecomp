// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the small moving pictures of the menu's card, one per setting, drawn with the scene's own brushes. Each follows the row's
// value (motion.value eases between the values), so a change is seen as it is made.
#include "controls.hpp"
#include "overlay_menu_scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gt4::overlay_menu {
namespace {

using gt4::overlay::Colour;
using gt4::overlay::Face;
using gt4::overlay::mix;
using gt4::overlay::rgb;

constexpr float kPi = 3.14159265f;
constexpr Colour kWhite = rgb(0xFFFFFF), kSilver = rgb(0xDEDEDE), kBlue = rgb(0x2C6BED), kLight = rgb(0x7FA8FF), kGreen = rgb(0x38C978), kRed = rgb(0xF05454),
                 kSteel = rgb(0x39404E), kDark = rgb(0x171C27);

Colour faded(Colour colour, float alpha) {
  colour.a *= alpha;
  return colour;
}
// 0 to 1 and back, softly, every `period` seconds.
float swing(float t, float period) { return 0.5f - 0.5f * std::cos(t * 2 * kPi / period); }

}  // namespace

void Scene::picture(const View::Item &item, const Motion &motion, Language language, const Area &area) {
  const float cx = area.x + area.w / 2, cy = area.y + area.h / 2, t = explained_for_;
  const bool portuguese = language == Language::pt_br;
  const auto turned = [&](Area place, float angle, float about_x, float about_y, float radius, const Colour &colour) {
    const float x = place.x + place.w / 2 - about_x, y = place.y + place.h / 2 - about_y, s = std::sin(angle), c = std::cos(angle);
    Shape shape = box({about_x + x * c - y * s - place.w / 2, about_y + x * s + y * c - place.h / 2, place.w, place.h}, radius, colour);
    shape.angle = angle;
    add(shape);
  };
  // A car from above, nose up.
  const auto car = [&](float x, float y, float size, const Colour &paint) {
    const float w = 58 * size, h = 124 * size;
    Shape shadow = box({x - w / 2, y - h / 2 + 8, w, h}, 20 * size, faded(rgb(0x000000), 0.6f));
    shadow.blur = 14;
    add(shadow);
    for (const float side : {-1.0f, 1.0f})
      for (const float axle : {-0.31f, 0.31f}) add(box({x + side * w * 0.47f - 5 * size, y + axle * h - 13 * size, 10 * size, 26 * size}, 3, rgb(0x0B0D12)));
    Shape body = box({x - w / 2, y - h / 2, w, h}, 20 * size, paint);
    body.colour_end = mix(paint, rgb(0x000000), 0.35f);
    body.gradient_x = 0.7f;
    body.gradient_y = 0.7f;
    add(body);
    add(box({x - w * 0.36f, y - h * 0.17f, w * 0.72f, h * 0.44f}, 11 * size, rgb(0x10151F)));                        // glass
    add(box({x - w * 0.29f, y - h * 0.05f, w * 0.58f, h * 0.20f}, 6 * size, mix(paint, rgb(0xFFFFFF), 0.12f)));      // roof
    for (const float side : {-1.0f, 1.0f}) {
      add(box({x + side * w * 0.33f - 6 * size, y - h * 0.475f, 12 * size, 6 * size}, 3, rgb(0xFFF3C9)));
      add(box({x + side * w * 0.33f - 7 * size, y + h * 0.445f, 14 * size, 5 * size}, 2, kRed));
    }
  };
  // A stick, its knob pushed by (x, y) in -1..1.
  const auto stick = [&](float x, float y, float push_x, float push_y, float light, const char *name = "R") {
    dot(x, y, 52, kDark);
    arc(x, y, 52, 3, 0, 2 * kPi, faded(kWhite, 0.25f));
    const float kx = x + push_x * 22, ky = y + push_y * 22;
    Shape shadow = box({kx - 32, ky - 26, 64, 64}, 32, faded(rgb(0x000000), 0.6f));
    shadow.blur = 10;
    add(shadow);
    dot(kx, ky, 33, kSteel);
    dot(kx, ky, 26, mix(rgb(0x272D39), kBlue, light));
    arc(kx, ky, 33, 2.5f, 0, 2 * kPi, faded(kWhite, 0.35f));
    words(name, Face::label, 22, kx, ky, kWhite, Align::centre);
  };
  const float all = fade_;

  if (item.id == "camera_360") {
    const float on = std::clamp(motion.value, 0.0f, 1.0f);
    const float wave = std::sin(t * 1.15f);
    const float car_x = cx - 96, stick_x = area.x + area.w - 112;
    car(car_x, cy, 0.92f, kBlue);
    if (on > 0.01f) {  // the camera goes round the car with the stick
      fade_ = all * on;
      const float angle = kPi / 2 - wave * kPi * 0.98f, orbit = 122;
      arc(car_x, cy, orbit, 2, 0, 2 * kPi, faded(kWhite, 0.16f));
      arc(car_x, cy, orbit + 1, 4, kPi / 2, angle - kPi / 2, faded(kLight, 0.85f));
      const float x = car_x + orbit * std::cos(angle), y = cy + orbit * std::sin(angle), look = angle + kPi;
      for (const float side : {-0.42f, 0.42f}) line(x, y, x + 62 * std::cos(look + side), y + 62 * std::sin(look + side), 2.5f, faded(kLight, 0.5f));
      turned({x - 19, y - 13, 38, 26}, look, x, y, 6, kWhite);
      turned({x + 15, y - 8, 14, 16}, look, x, y, 3, kWhite);
      turned({x - 9, y - 6, 12, 12}, look, x, y, 6, kBlue);
      stick(stick_x, cy, wave, 0, 1);
      chevron(stick_x - 72, cy, 9, 4, false, faded(kLight, 0.35f + 0.65f * std::max(-wave, 0.0f)));
      chevron(stick_x + 72, cy, 9, 4, true, faded(kLight, 0.35f + 0.65f * std::max(wave, 0.0f)));
    }
    if (on < 0.99f) {  // the stick is throttle and brake
      fade_ = all * (1 - on);
      const float gas = std::max(wave, 0.0f), brake = std::max(-wave, 0.0f);
      stick(stick_x, cy, 0, -wave, 0);
      const auto pedal = [&](float x, float amount, const Colour &colour, const char *name) {
        add(box({x - 9, cy - 84, 18, 150}, 9, faded(kWhite, 0.10f)));
        add(box({x - 9, cy + 66 - 150 * std::max(amount, 0.12f), 18, 150 * std::max(amount, 0.12f)}, 9, mix(faded(colour, 0.45f), colour, amount)));
        words(name, Face::label, 17, x, cy + 90, mix(faded(kSilver, 0.6f), colour, amount), Align::centre);
      };
      pedal(car_x + 92, gas, kGreen, portuguese ? "ACEL." : "GAS");
      pedal(car_x - 92, brake, kRed, portuguese ? "FREIO" : "BRAKE");
      for (int streak = 0; streak < 4; ++streak) {  // the road runs with the throttle
        const float x = car_x + (streak - 1.5f) * 22, run = std::fmod(t * (60 + 200 * gas) + 37 * streak, 60.0f);
        line(x, cy + 74 + run * 0.6f, x, cy + 88 + run, 2.5f, faded(kLight, 0.5f * gas * (1 - run / 60)));
      }
    }
  } else if (item.id == "camera_zoom") {
    // The road from behind the car; everything grows with the zoom.
    const float zoom = 0.5f + 1.5f * std::clamp(motion.value, 0.0f, 1.0f), horizon = cy - 40;
    Shape sky = box(area, 16, rgb(0x0E1A38));
    sky.colour_end = rgb(0x3C5FAE);
    sky.gradient_y = 3;  // done by the horizon
    sky.opacity = 0.7f;
    add(sky);
    for (int hill = -3; hill <= 3; ++hill) dot(cx + hill * 95 * zoom, horizon + 92 * zoom, 104 * zoom, rgb(0x101B33));
    add(box({area.x, horizon, area.w, 40}, 0, rgb(0x141A26)));
    add(box({area.x, horizon, area.w, area.y + area.h - horizon}, 16, rgb(0x141A26)));
    for (const float side : {-1.0f, 1.0f}) line(cx + side * 16, horizon, cx + side * 330 * zoom, horizon + 300, 5, faded(kWhite, 0.8f));
    for (int mark = 0; mark < 5; ++mark) {
      const float depth = std::fmod(mark * 0.2f + t * 0.35f, 1.0f), near = depth * depth;
      add(box({cx - 1 - 5 * near * zoom, horizon + 200 * near, 2 + 10 * near * zoom, 4 + 34 * near}, 2, faded(kWhite, 0.7f * depth)));
    }
    const float w = 108 * zoom, h = 66 * zoom, y = horizon + 62 + 38 * zoom;  // the car's back
    Shape shadow = box({cx - w * 0.52f, y + h * 0.36f, w * 1.04f, h * 0.24f}, h * 0.12f, faded(rgb(0x000000), 0.8f));
    shadow.blur = 8;
    add(shadow);
    for (const float side : {-1.0f, 1.0f}) add(box({cx + side * w * 0.38f - w * 0.09f, y + h * 0.16f, w * 0.18f, h * 0.38f}, 4, rgb(0x07090D)));
    add(box({cx - w * 0.36f, y - h * 0.58f, w * 0.72f, h * 0.66f}, w * 0.12f, rgb(0x1D4FB8)));
    add(box({cx - w * 0.29f, y - h * 0.48f, w * 0.58f, h * 0.36f}, w * 0.07f, rgb(0x0C111B)));
    add(box({cx - w * 0.5f, y - h * 0.16f, w, h * 0.56f}, w * 0.09f, kBlue));
    for (const float side : {-1.0f, 1.0f}) add(box({cx + side * w * 0.37f - w * 0.09f, y - h * 0.05f, w * 0.18f, h * 0.15f}, 4, kRed));
    for (const float side_x : {-1.0f, 1.0f}) {  // the viewfinder
      for (const float side_y : {-1.0f, 1.0f}) {
        const float x = cx + side_x * 236, corner_y = cy + side_y * 132;
        line(x, corner_y, x - side_x * 28, corner_y, 3.5f, faded(kWhite, 0.8f));
        line(x, corner_y, x, corner_y - side_y * 28, 3.5f, faded(kWhite, 0.8f));
      }
    }
  } else if (item.id == "lstick_curve") {
    // The stick moves from side to side; the graph shows how much of it the car gets.
    const auto &curves = gt4::controls::curves;
    const float at = std::clamp(motion.value, 0.0f, static_cast<float>(curves.size() - 1));
    const std::size_t from = static_cast<std::size_t>(at), to = std::min(from + 1, curves.size() - 1);
    const auto answer = [&](float push) {
      const float first = static_cast<float>(gt4::controls::shape_curve(push, curves[from])), second = static_cast<float>(gt4::controls::shape_curve(push, curves[to]));
      return first + (second - first) * (at - static_cast<float>(from));
    };
    const float push = std::sin(t * 1.3f), amount = std::fabs(push), steer = (push < 0 ? -1.0f : 1.0f) * answer(amount);
    const float stick_x = area.x + 104, car_x = cx - 16;
    stick(stick_x, cy, push, 0, amount, "L");
    chevron(stick_x - 72, cy, 9, 4, false, faded(kLight, 0.35f + 0.65f * std::max(-push, 0.0f)));
    chevron(stick_x + 72, cy, 9, 4, true, faded(kLight, 0.35f + 0.65f * std::max(push, 0.0f)));
    for (const float side : {-1.0f, 1.0f}) turned({car_x + side * 24 - 6, cy - 46, 12, 32}, steer * 0.62f, car_x + side * 24, cy - 30, 4, kSilver);
    car(car_x, cy, 0.84f, kBlue);
    constexpr float kSide = 168;
    const float left = area.x + area.w - kSide - 34, bottom = cy + kSide / 2;
    add(box({left - 12, bottom - kSide - 12, kSide + 24, kSide + 24}, 12, faded(rgb(0x05070C), 0.55f)));
    line(left, bottom, left + kSide, bottom - kSide, 2, faded(kWhite, 0.16f));  // linear, to compare with
    constexpr int kPieces = 28;
    for (int piece = 0; piece < kPieces; ++piece) {
      const float a = static_cast<float>(piece) / kPieces, b = static_cast<float>(piece + 1) / kPieces;
      line(left + kSide * a, bottom - kSide * answer(a), left + kSide * b, bottom - kSide * answer(b), 4.5f, a <= amount ? kLight : faded(kLight, 0.35f));
    }
    dot(left + kSide * amount, bottom - kSide * answer(amount), 9, kWhite);
    dot(left + kSide * amount, bottom - kSide * answer(amount), 5.5f, kBlue);
  } else if (item.id == "trigger_full_range") {
    // The same squeeze of the trigger, in the game's 46 levels or in 255.
    const float full = std::clamp(motion.value, 0.0f, 1.0f), squeeze = swing(t, 3.6f);
    const float shown_steps = full > 0.5f ? 255.0f : 11.0f;  // the stock steps drawn wider than they are, to be seen
    const float reached = std::round(squeeze * shown_steps) / shown_steps;
    const float pad_x = area.x + 118;
    turned({pad_x - 46, cy - 62, 92, 128}, 0.16f + 0.24f * squeeze, pad_x - 30, cy - 62, 30, kSteel);
    turned({pad_x - 36, cy - 52, 72, 106}, 0.16f + 0.24f * squeeze, pad_x - 30, cy - 62, 24, mix(rgb(0x272D39), kBlue, squeeze));
    words("R2", Face::label, 30, pad_x - 8 - 16 * squeeze, cy + 6, kWhite, Align::centre);
    const float x = area.x + 226, w = area.w - 266, top = cy - 62, height = 84;
    constexpr int kBars = 33;
    for (int bar = 0; bar < kBars; ++bar) {
      const float at = (bar + 1.0f) / kBars, stepped = std::ceil(at * 11.0f) / 11.0f, level = stepped + (at - stepped) * full;
      const float bar_w = w / kBars, bar_h = height * level;
      add(box({x + bar * bar_w, top + height - bar_h, bar_w - 2.0f, bar_h}, 2, at <= reached + 0.001f ? mix(kBlue, kLight, at) : faded(kWhite, 0.13f)));
    }
    char text[32];
    std::snprintf(text, sizeof text, "%d%%", static_cast<int>(std::lround(reached * 100)));
    words(text, Face::title, 27, x, cy + 58, kWhite);
    words(full > 0.5f ? (portuguese ? "255 NÍVEIS" : "255 LEVELS") : (portuguese ? "46 NÍVEIS" : "46 LEVELS"), Face::label, 21, x + w, cy + 58, kLight, Align::right, 1);
  } else if (item.id == "wheel_force") {
    const float force = std::clamp(motion.value, 0.0f, 1.0f) * 2;  // 1 is what the game asks for
    const float turn = 0.34f * std::sin(t * 1.4f) + 0.018f * force * std::sin(t * 41.0f);
    const float radius = 106;
    for (const float side : {-1.0f, 1.0f}) {  // the wheel pushes back
      for (int wave = 0; wave < 3; ++wave) {
        const float lit = std::clamp(force * 1.5f - wave, 0.0f, 1.0f) * (0.55f + 0.45f * std::sin(t * 6 - wave * 0.9f));
        arc(cx, cy, radius + 28 + 20.0f * wave, 5, (side > 0 ? 0 : kPi) - 0.42f, 0.84f, mix(faded(kWhite, 0.10f), kLight, std::max(lit, 0.0f)));
      }
    }
    arc(cx, cy, radius, 23, 0, 2 * kPi, rgb(0x10131A));
    arc(cx, cy, radius - 2, 19, 0, 2 * kPi, rgb(0x343B49));
    for (const float grip : {0.0f, kPi}) arc(cx, cy, radius, 23, grip + turn - 0.5f, 1.0f, rgb(0x1B202B));
    arc(cx, cy, radius, 23, turn - kPi / 2 - 0.05f, 0.1f, kBlue);
    for (const float spoke : {0.12f, kPi - 0.12f, kPi / 2}) {
      const float angle = spoke + turn;
      line(cx + 22 * std::cos(angle), cy + 22 * std::sin(angle), cx + 88 * std::cos(angle), cy + 88 * std::sin(angle), 17, rgb(0x2A303C));
    }
    dot(cx, cy, 36, rgb(0x343B49));
    dot(cx, cy, 30, kDark);
    words("GT", Face::title, 17, cx, cy, kSilver, Align::centre);
  } else if (item.id == "performance_hud") {
    const float fps = std::clamp(motion.value, 0.0f, 1.0f), full = std::clamp(motion.value - 1, 0.0f, 1.0f);
    const Area screen{cx - 190, cy - 112, 380, 214};
    add(box({screen.x - 7, screen.y - 7, screen.w + 14, screen.h + 14}, 14, rgb(0x2B313D)));
    Shape sky = box(screen, 8, rgb(0x10224C));
    sky.colour_end = rgb(0x0A0F1B);
    sky.gradient_y = 1;
    add(sky);
    add(box({cx - 34, screen.y + screen.h + 7, 68, 16}, 0, rgb(0x2B313D)));
    add(box({cx - 78, screen.y + screen.h + 22, 156, 8}, 4, rgb(0x2B313D)));
    for (const float side : {-1.0f, 1.0f}) line(cx + side * 10, screen.y + 96, cx + side * 150, screen.y + screen.h - 6, 3.5f, faded(kWhite, 0.4f));
    car(cx, screen.y + 152, 0.5f, rgb(0x9FB4DA));
    if (fps > 0.01f) {
      fade_ = all * fps;
      const float grown = 100.0f * full;
      add(box({screen.x + 14, screen.y + 14, 112 + 72 * full, 36 + grown}, 9, faded(rgb(0x05070C), 0.85f)));
      words(std::fmod(t, 2.4f) < 1.9f ? "60" : "59", Face::title, 18, screen.x + 28, screen.y + 32, kGreen);
      words("FPS", Face::label, 18, screen.x + 78, screen.y + 32, kSilver);
      if (full > 0.01f) {
        fade_ = all * full;
        for (int bar = 0; bar < 26; ++bar) {
          const float height = 15 + 5 * std::sin(t * 5 + bar * 0.9f) + 4 * std::sin(t * 2.3f + bar * 2.1f);
          add(box({screen.x + 27 + bar * 6.0f, screen.y + 92 - height, 4, height}, 1.5f, bar == 25 ? kGreen : faded(kGreen, 0.6f)));
        }
        const auto meter = [&](float y, float share, const char *name) {
          words(name, Face::label, 14, screen.x + 28, y, kSilver);
          add(box({screen.x + 66, y - 3, 116, 6}, 3, faded(kWhite, 0.14f)));
          add(box({screen.x + 66, y - 3, 116 * share, 6}, 3, kLight));
        };
        meter(screen.y + 110, 0.42f + 0.05f * std::sin(t * 1.7f), "CPU");
        meter(screen.y + 130, 0.63f + 0.06f * std::sin(t * 1.3f), "GPU");
      }
    }
  } else if (item.id == "fullscreen") {
    const float whole = std::clamp(motion.value, 0.0f, 1.0f);
    const Area screen{cx - 196, cy - 116, 392, 220};
    add(box({screen.x - 8, screen.y - 8, screen.w + 16, screen.h + 16}, 14, rgb(0x2B313D)));
    add(box(screen, 8, rgb(0x0C1220)));
    add(box({cx - 34, screen.y + screen.h + 8, 68, 16}, 0, rgb(0x2B313D)));
    add(box({cx - 78, screen.y + screen.h + 23, 156, 8}, 4, rgb(0x2B313D)));
    const float w = 218 + (screen.w - 218) * whole, h = 124 + (screen.h - 124) * whole, bar = 16 * (1 - whole);
    const Area window{cx - w / 2, screen.y + (screen.h - h) / 2, w, h};
    Shape game = box(window, 8, rgb(0x3D76EE));
    game.colour_end = rgb(0x13265A);
    game.gradient_x = 0.5f;
    game.gradient_y = 0.8f;
    add(game);
    if (bar > 0.5f) {
      add(box({window.x, window.y, window.w, bar + 6}, 8, faded(kWhite, 0.85f * (1 - whole))));
      for (int light = 0; light < 3; ++light) dot(window.x + window.w - 14 - 14 * light, window.y + bar / 2 + 3, 3.5f, faded(kDark, 1 - whole));
    }
    words("GT4", Face::title, 24 + 14 * whole, cx, window.y + window.h / 2 + bar / 2, kWhite, Align::centre);
    const float beat = 4 * std::sin(t * 4);
    for (const float side_x : {-1.0f, 1.0f}) {
      for (const float side_y : {-1.0f, 1.0f}) {
        const float x = cx + side_x * (w / 2 - 20 + beat), y = window.y + window.h / 2 + side_y * (h / 2 - 20 + beat) + bar / 2 * (side_y < 0 ? 1 : 0);
        line(x, y, x - side_x * 13, y, 3, faded(kWhite, 0.75f));
        line(x, y, x, y - side_y * 13, 3, faded(kWhite, 0.75f));
      }
    }
  } else if (item.id == "language") {
    const float at = std::clamp(motion.value, 0.0f, 1.0f);
    const auto bubble = [&](float x, float y, float strength, const char *text, const char *name, float tail) {
      const float w = 190, h = 116, lift = 7 * strength * std::sin(t * 2.2f);
      Shape glow = box({x - w / 2, y - h / 2 + 8 - lift, w, h}, 24, faded(kBlue, 0.7f * strength));
      glow.blur = 26;
      add(glow);
      turned({x + tail * 46 - 15, y + h / 2 - 18 - lift, 30, 30}, kPi / 4, x + tail * 46, y + h / 2 - 3 - lift, 5, mix(kSteel, kBlue, strength));
      add(box({x - w / 2, y - h / 2 - lift, w, h}, 24, mix(kSteel, kBlue, strength)));
      words(text, Face::strong, 40, x, y - 10 - lift, mix(faded(kSilver, 0.6f), kWhite, strength), Align::centre);
      words(name, Face::label, 17, x, y + 32 - lift, faded(kWhite, 0.45f + 0.45f * strength), Align::centre, 1);
    };
    bubble(cx - 112, cy - 26, 1 - at, "Hello", "ENGLISH", -1);
    bubble(cx + 112, cy + 26, at, "Olá", "PORTUGUÊS", 1);
  } else if (item.id == "quit") {
    const float beat = swing(t, 2.2f);
    Shape glow = box({cx - 70, cy - 70, 140, 140}, 70, faded(kRed, 0.16f + 0.18f * beat));
    glow.blur = 44;
    add(glow);
    arc(cx, cy + 6, 66, 12, -kPi / 2 + 0.62f, 2 * kPi - 1.24f, kWhite);
    line(cx, cy - 72, cx, cy - 12, 12, mix(kWhite, kRed, beat));
  } else {  // resume, and any row without a picture of its own
    for (int ring = 0; ring < 3; ++ring) {
      const float age = std::fmod(t * 0.45f + ring / 3.0f, 1.0f);
      arc(cx, cy, 58 + 104 * age, 2.5f, 0, 2 * kPi, faded(kLight, 0.55f * (1 - age)));
    }
    dot(cx, cy, 60, kBlue);
    for (int step = 0; step < 18; ++step) {  // a triangle of rounded strokes
      const float down = step / 17.0f, half = 27 * (1 - down);
      line(cx - 15 + 40 * down, cy - half, cx - 15 + 40 * down, cy + half, 5, kWhite);
    }
  }
  fade_ = all;
}

}  // namespace gt4::overlay_menu
