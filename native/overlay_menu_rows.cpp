// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: see overlay_menu_rows.hpp.
#include "overlay_menu_rows.hpp"

#include "camera_360.hpp"
#include "fov_adjust.hpp"
#include "overlay_surface.hpp"
#include "trigger_range.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace gt4::overlay_menu {
namespace {

const char *on_off(int value) { return value != 0 ? "on" : "off"; }

Row toggle(const char *id, Text label, Text help, bool on, std::function<void(int)> apply) {
  Row row;
  row.id = id;
  row.kind = RowKind::toggle;
  row.label = std::move(label);
  row.help = std::move(help);
  row.value = on ? 1 : 0;
  row.apply = std::move(apply);
  return row;
}

Row action(const char *id, Text label, Text help, std::function<void()> run) {
  Row row;
  row.id = id;
  row.kind = RowKind::action;
  row.label = std::move(label);
  row.help = std::move(help);
  row.run = std::move(run);
  return row;
}

Row slider(const char *id, Text label, Text help, int value, int minimum, int maximum, int step, std::function<void(int)> apply) {
  Row row;
  row.id = id;
  row.kind = RowKind::slider;
  row.label = std::move(label);
  row.help = std::move(help);
  row.minimum = minimum;
  row.maximum = maximum;
  row.step = step;
  row.value = std::clamp(value, minimum, maximum);
  row.apply = std::move(apply);
  return row;
}

}  // namespace

int zoom_percent() { return fov_adjust::percent_from_steps(fov_adjust::current_steps()); }

void set_zoom_percent(int percent) { fov_adjust::set_steps(fov_adjust::steps_from_percent(percent)); }

std::vector<Row> game_rows(const GameControls &controls) {
  std::vector<Row> rows;
  const auto remember = controls.remember;
  // The heading goes to the first row of its group that this session has.
  Text heading;
  const auto add = [&](Row row) {
    row.section = std::exchange(heading, Text{});
    rows.push_back(std::move(row));
  };

  add(action("resume", {"Resume", "Continuar"}, {"Back to the game.", "Volta ao jogo."}, controls.resume));

  heading = {"CAMERA", "CÂMERA"};
  if (camera360::active_addresses().complete()) {
    add(toggle("camera_360", {"360 camera", "Câmera 360"},
                          {"On: the right stick turns the camera around the car. Off: the right stick is throttle and brake, as in the original game.",
                           "Ligada: o analógico direito gira a câmera em volta do carro. Desligada: o analógico direito vira acelerador e freio, "
                           "como no jogo original."},
                          camera360::enabled(), [remember](int value) {
                            if (camera360::set_enabled(value != 0)) remember("camera_360", on_off(value));
                          }));
  }
  if (fov_adjust::enabled()) {
    Row row = slider(kZoomRow, {"Camera zoom", "Zoom da câmera"},
                     {"More zoom brings the road closer; less shows more of it. The same as R3 + D-pad, and kept for the next time.",
                      "Mais zoom aproxima a pista; menos zoom mostra mais dela. O mesmo que R3 + direcional, e fica salvo para a próxima vez."},
                     zoom_percent(), 50, 200, 5, [remember](int value) {
                       set_zoom_percent(value);
                       remember(kZoomRow, std::to_string(value));
                     });
    row.value_text = [](int value) {
      char text[16];
      std::snprintf(text, sizeof text, "%d.%02dx", value / 100, value % 100);
      return std::string(text);
    };
    add(std::move(row));
  }
  heading = {"CONTROLS", "CONTROLES"};
  {
    Row row;
    row.id = kSteeringRow;
    row.kind = RowKind::choice;
    row.label = {"Steering response", "Sensibilidade da direção"};
    row.help = {"How the car answers to the left stick. Linear follows the stick; Quadratic and Cubic are gentler near the centre, for small "
                "corrections; Sublinear and Logarithmic answer sooner.",
                "Como o carro responde ao analógico esquerdo. Linear segue o analógico; Quadrática e Cúbica são mais suaves perto do centro, "
                "para correções pequenas; Sublinear e Logarítmica respondem mais cedo."};
    row.values = {{"Linear", "Linear"}, {"Quadratic", "Quadrática"}, {"Cubic", "Cúbica"}, {"S-Curve", "Curva S"},
                  {"Smooth", "Suave"}, {"Sublinear", "Sublinear"}, {"Logarithmic", "Logarítmica"}};  // the order of gt4::controls::curves
    const auto &curves = gt4::controls::curves;
    row.value = static_cast<int>(std::find(curves.begin(), curves.end(), controls.steering_curve) - curves.begin());
    row.apply = [remember, set = controls.set_steering_curve](int value) {
      const gt4::controls::Curve curve = gt4::controls::curves[static_cast<std::size_t>(value)];
      set(curve);
      remember(kSteeringRow, gt4::controls::curve_name(curve));
    };
    add(std::move(row));
  }
  add(toggle("trigger_full_range", {"Full trigger range", "Gatilhos com curso completo"},
                        {"On: throttle and brake follow the trigger in about 255 fine steps. Off: the 46 and 85 steps of the original game.",
                         "Ligado: acelerador e freio seguem o gatilho em cerca de 255 passos finos. Desligado: os 46 e 85 passos do jogo original."},
                        trigger_range::enabled(), [remember](int value) {
                          trigger_range::set_enabled(value != 0);
                          gt4::controls::set_pressure_scale(value != 0 ? gt4::controls::PressureScale::full : gt4::controls::PressureScale::stock);
                          remember("trigger_full_range", on_off(value));
                        }));
  if (controls.force_strength) {
    const auto set = controls.set_force_strength;
    Row row = slider("wheel_force", {"Force feedback", "Força do volante"},
                     {"How strongly the wheel pushes back. 100% is what the game asks for.",
                      "O quanto o volante resiste. 100% é a força que o jogo pede."},
                     static_cast<int>(std::lround(controls.force_strength() * 100.0)), 0, 200, 5, [remember, set](int value) {
                       set(value / 100.0);
                       remember("wheel_force", std::to_string(value));
                     });
    row.value_text = [](int value) { return std::to_string(value) + "%"; };
    add(std::move(row));
  }
  heading = {"SCREEN", "TELA"};
  {
    Row row;
    row.id = "performance_hud";
    row.kind = RowKind::choice;
    row.label = {"Performance display", "Painel de desempenho"};
    row.help = {"Shows the frame rate in the corner, or everything: frame times, processor, graphics card and memory.",
                "Mostra os quadros por segundo no canto, ou tudo: tempo dos quadros, processador, placa de vídeo e memória."};
    row.values = {{"Off", "Desligado"}, {"FPS only", "Só FPS"}, {"Full", "Completo"}};
    row.value = std::clamp(controls.performance_display, overlay::kHudOff, overlay::kHudFull);
    row.apply = [remember](int value) {
      static constexpr const char *kStored[] = {"off", "fps", "full"};  // the launcher's values
      overlay::performance_display_request().store(value, std::memory_order_relaxed);
      remember("performance_hud", kStored[value]);
    };
    add(std::move(row));
  }
  add(toggle(kFullscreenRow, {"Fullscreen", "Tela cheia"}, {"The same as Alt+Enter.", "O mesmo que Alt+Enter."}, controls.fullscreen(),
                        [remember, set = controls.set_fullscreen](int value) {
                          set(value != 0);
                          remember("fullscreen", on_off(value));
                        }));
  heading = {"GAME", "JOGO"};
  {
    Row row;
    row.id = "language";
    row.kind = RowKind::choice;
    row.label = {"Menu language", "Idioma do menu"};
    row.help = {"The language of this menu and of the launcher. The game's own texts do not change.",
                "O idioma deste menu e do launcher. Os textos do próprio jogo não mudam."};
    row.values = {{"English", "English"}, {"Português", "Português"}};
    row.value = controls.language() == Language::pt_br ? 1 : 0;
    row.apply = [remember, set = controls.set_language](int value) {
      set(value == 1 ? Language::pt_br : Language::en_us);
      remember("language", value == 1 ? "pt-BR" : "en-US");
    };
    add(std::move(row));
  }
  {
    Row row = action("quit", {"Quit game", "Sair do jogo"}, {"Closes the game. Save first in the game's own menu.", "Fecha o jogo. Salve antes no menu do próprio jogo."},
                     controls.quit);
    row.question = Text{"Quit the game? What was not saved is lost.", "Sair do jogo? O que não foi salvo se perde."};
    add(std::move(row));
  }
  return rows;
}

}  // namespace gt4::overlay_menu
