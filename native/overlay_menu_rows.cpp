// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218, TASK-222: see overlay_menu_rows.hpp.
#include "overlay_menu_rows.hpp"

#include "camera_360.hpp"
#include "fov_adjust.hpp"
#include "overlay_surface.hpp"
#include "trigger_range.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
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

Row choice(const char *id, Text label, Text help, std::vector<Text> values, int value, std::function<void(int)> apply) {
  Row row;
  row.id = id;
  row.kind = RowKind::choice;
  row.label = std::move(label);
  row.help = std::move(help);
  row.values = std::move(values);
  row.value = value;
  row.apply = std::move(apply);
  return row;
}

}  // namespace

int zoom_percent() { return fov_adjust::percent_from_steps(fov_adjust::current_steps()); }

void set_zoom_percent(int percent) { fov_adjust::set_steps(fov_adjust::steps_from_percent(percent)); }

std::vector<Text> game_pages() { return {{"GAME", "JOGO"}, {"PICTURE", "IMAGEM"}, {"CONTROLS", "CONTROLES"}}; }

std::vector<RenderScale> scale_choices(const GameControls &controls) {
  std::vector<RenderScale> scales = controls.scales;
  if (scales.empty())
    for (int multiplier = 1; multiplier <= 8; ++multiplier) scales.push_back({0, multiplier});
  // The scale of this session, when it is none of them (a bench, or a card that takes less than was asked for).
  if (controls.graphics) {
    const int now = controls.graphics->scale;
    const auto place = std::find_if(scales.begin(), scales.end(), [now](const RenderScale &scale) { return scale.multiplier >= now; });
    if (place == scales.end() || place->multiplier != now) scales.insert(place, {0, now});
  }
  return scales;
}

namespace {

void game_page(const GameControls &controls, const std::function<void(Row)> &add) {
  const auto remember = controls.remember;
  add(action("resume", {"Resume", "Continuar"}, {"Back to the game.", "Volta ao jogo."}, controls.resume));
  if (camera360::active_addresses().complete()) {
    add(toggle("camera_360", {"360 camera", "Câmera 360"},
               {"On: the right stick turns the camera around the car. Off: the right stick is throttle and brake, as in the original game.",
                "Ligada: o analógico direito gira a câmera em volta do carro. Desligada: o analógico direito vira acelerador e freio, como no "
                "jogo original."},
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
  add(choice("language", {"Menu language", "Idioma do menu"},
             {"The language of this menu and of the launcher. The game's own texts do not change.",
              "O idioma deste menu e do launcher. Os textos do próprio jogo não mudam."},
             {{"English", "English"}, {"Português", "Português"}}, controls.language() == Language::pt_br ? 1 : 0,
             [remember, set = controls.set_language](int value) {
               set(value == 1 ? Language::pt_br : Language::en_us);
               remember("language", value == 1 ? "pt-BR" : "en-US");
             }));
  Row row = action("quit", {"Quit game", "Sair do jogo"},
                   {"Closes the game. Save first in the game's own menu.", "Fecha o jogo. Salve antes no menu do próprio jogo."}, controls.quit);
  row.question = Text{"Quit the game? What was not saved is lost.", "Sair do jogo? O que não foi salvo se perde."};
  add(std::move(row));
}

void picture_page(const GameControls &controls, const std::function<void(Row)> &add) {
  const auto remember = controls.remember;
  if (controls.graphics) {
    // Every row changes its part of the one copy they share.
    const auto graphics = std::make_shared<gt4::live::Graphics>(*controls.graphics);
    const auto changed = [graphics, set = controls.set_graphics] { set(*graphics); };
    const std::vector<RenderScale> scales = scale_choices(controls);
    std::vector<Text> names;
    int now = 0;
    for (const RenderScale &scale : scales) {
      if (scale.multiplier == graphics->scale) now = static_cast<int>(names.size());
      const std::string size = std::to_string(640 * scale.multiplier) + "x" + std::to_string(360 * scale.multiplier);  // the launcher's words
      names.push_back({size, size});
    }
    add(choice(kScaleRow, {"Resolution", "Resolução"},
               {"The size the game is drawn at. Higher is sharper and heavier for the graphics card. It changes when you close this menu; the "
                "first time, the graphics are prepared for the new size.",
                "O tamanho em que o jogo é desenhado. Maior é mais nítido e mais pesado para a placa de vídeo. Muda quando você fecha este "
                "menu; na primeira vez, os gráficos são preparados para o novo tamanho."},
               std::move(names), now, [=](int value) {
                 const RenderScale &chosen = scales[static_cast<std::size_t>(value)];
                 graphics->scale = chosen.multiplier;
                 changed();
                 if (chosen.percent > 0) remember(kScaleRow, std::to_string(chosen.percent));
               }));
    if (controls.frame_rate != 0) {
      add(choice("frame_rate", {"Frame rate in races", "Quadros por segundo na corrida"},
                 {"60 is the game's own. 30 draws every second picture, for a PC that cannot hold 60; the driving is the same. Menus stay at 60.",
                  "60 é o do próprio jogo. 30 desenha uma imagem sim, outra não, para um PC que não segura 60; a direção é a mesma. Os menus "
                  "continuam em 60."},
                 {{"60 FPS", "60 FPS"}, {"30 FPS", "30 FPS"}}, controls.frame_rate == 30 ? 1 : 0, [remember, set = controls.set_frame_rate](int value) {
                   set(value == 1 ? 30 : 60);
                   remember("frame_rate", value == 1 ? "30" : "60");
                 }));
    }
    const auto part = [&](const char *id, Text label, Text help, bool gt4::live::Graphics::*member, const char *on, const char *off) {
      add(toggle(id, std::move(label), std::move(help), (*graphics).*member, [=](int value) {
        (*graphics).*member = value != 0;
        changed();
        remember(id, value != 0 ? on : off);
      }));
    };
    using gt4::live::Graphics;
    part("vsync", {"VSync", "VSync"},
         {"On: whole pictures, in step with the screen. Off: a little less delay in the controls, and the picture may tear.",
          "Ligado: imagens inteiras, no ritmo da tela. Desligado: um pouco menos de atraso nos comandos, e a imagem pode rasgar."},
         &Graphics::vsync, "on", "off");
    part("fxaa", {"Anti-aliasing", "Suavização de bordas"},
         {"Softens the jagged edges of the race picture (FXAA). Very light.", "Suaviza as bordas serrilhadas da corrida (FXAA). Muito leve."},
         &Graphics::fxaa, "true", "false");
    add(choice("coregs_sharpening", {"Sharpening", "Nitidez"},
               {"Makes the details of the picture crisper (FSR). You see it at once behind this menu.",
                "Deixa os detalhes da imagem mais vivos (FSR). Dá para ver na hora atrás deste menu."},
               {{"Off", "Desligada"}, {"Mild", "Leve"}, {"Medium", "Média"}, {"Strong", "Forte"}}, graphics->sharpening, [=](int value) {
                 static constexpr const char *kStored[] = {"off", "mild", "medium", "strong"};
                 graphics->sharpening = value;
                 changed();
                 remember("coregs_sharpening", kStored[value]);
               }));
    part("effect_targets", {"Small effects in full resolution", "Efeitos em alta resolução"},
         {"Glow and reflections as sharp as the rest of the picture. Off: softer and lighter for the graphics card.",
          "Brilhos e reflexos tão nítidos quanto o resto da imagem. Desligado: mais suaves e mais leves para a placa de vídeo."},
         &Graphics::full_effect_targets, "full", "1x");
    part("effect_flares", {"Lights glare", "Brilho das luzes"},
         {"The glare of lights at night and of the sun. Off is lighter for the PC.", "O clarão das luzes à noite e do sol. Desligado é mais leve para o PC."},
         &Graphics::flares, "true", "false");
    part("effect_road_sheen", {"Road sheen", "Brilho do asfalto"},
         {"The light the road gives back. Off is lighter for the graphics card.", "A luz que o asfalto devolve. Desligado é mais leve para a placa de vídeo."},
         &Graphics::road_sheen, "true", "false");
    if (controls.has_textures) {
      part("texture_load", {"Custom textures", "Texturas personalizadas"},
           {"The packs of your Textures folder. Off: the game's own textures.", "Os pacotes da sua pasta Textures. Desligado: as texturas do próprio jogo."},
           &Graphics::textures, "true", "false");
    }
  }
  add(choice("performance_hud", {"Performance display", "Painel de desempenho"},
             {"Shows the frame rate in the corner, or everything: frame times, processor, graphics card and memory.",
              "Mostra os quadros por segundo no canto, ou tudo: tempo dos quadros, processador, placa de vídeo e memória."},
             {{"Off", "Desligado"}, {"FPS only", "Só FPS"}, {"Full", "Completo"}}, std::clamp(controls.performance_display, overlay::kHudOff, overlay::kHudFull),
             [remember](int value) {
               static constexpr const char *kStored[] = {"off", "fps", "full"};  // the launcher's values
               overlay::performance_display_request().store(value, std::memory_order_relaxed);
               remember("performance_hud", kStored[value]);
             }));
  add(toggle(kFullscreenRow, {"Fullscreen", "Tela cheia"}, {"The same as Alt+Enter.", "O mesmo que Alt+Enter."}, controls.fullscreen(),
             [remember, set = controls.set_fullscreen](int value) {
               set(value != 0);
               remember("fullscreen", on_off(value));
             }));
}

void controls_page(const GameControls &controls, const std::function<void(Row)> &add) {
  const auto remember = controls.remember;
  const auto set = controls.set_analog;
  const auto changed = [remember, set](const std::string &id, const std::string &value) {
    set(id, value);
    remember(id, value);
  };
  const auto dead_zone = [&](const std::string &input, Text label, Text help) {
    const std::string id = input + "_deadzone";
    const int now = static_cast<int>(std::lround(gt4::controls::analog_tuning(controls.analog, input).deadzone * 100.0));
    Row row = slider(id.c_str(), std::move(label), std::move(help), now, 0, 95, 1, [=](int value) { changed(id, std::to_string(value)); });
    row.value_text = [](int value) { return std::to_string(value) + "%"; };
    add(std::move(row));
  };
  const auto response = [&](const std::string &input, Text label, Text help) {
    const std::string id = input + "_curve";
    const auto &curves = gt4::controls::curves;
    const auto now = std::find(curves.begin(), curves.end(), gt4::controls::analog_tuning(controls.analog, input).curve);
    add(choice(id.c_str(), std::move(label), std::move(help),
               {{"Linear", "Linear"}, {"Quadratic", "Quadrática"}, {"Cubic", "Cúbica"}, {"S-Curve", "Curva S"},  // the order of `curves`
                {"Smooth", "Suave"}, {"Sublinear", "Sublinear"}, {"Logarithmic", "Logarítmica"}},
               static_cast<int>(now - curves.begin()), [=](int value) { changed(id, gt4::controls::curve_name(gt4::controls::curves[static_cast<std::size_t>(value)])); }));
  };

  response("lstick", {"Steering response", "Sensibilidade da direção"},
           {"How the car answers to the left stick. Linear follows the stick; Quadratic and Cubic are gentler near the centre, for small "
            "corrections; Sublinear and Logarithmic answer sooner.",
            "Como o carro responde ao analógico esquerdo. Linear segue o analógico; Quadrática e Cúbica são mais suaves perto do centro, "
            "para correções pequenas; Sublinear e Logarítmica respondem mais cedo."});
  dead_zone("lstick", {"Left stick dead zone", "Zona morta esquerda"},
            {"How far the left stick moves before the game feels it. Raise it if the car steers with the stick at rest.",
             "Quanto o analógico esquerdo anda antes de o jogo sentir. Aumente se o carro vira com o analógico parado."});
  dead_zone("rstick", {"Right stick dead zone", "Zona morta direita"},
            {"How far the right stick moves before the game feels it. Raise it if the camera turns with the stick at rest.",
             "Quanto o analógico direito anda antes de o jogo sentir. Aumente se a câmera gira com o analógico parado."});
  add(toggle("trigger_full_range", {"Full trigger range", "Gatilhos com curso completo"},
             {"On: throttle and brake follow the trigger in about 255 fine steps. Off: the 46 and 85 steps of the original game.",
              "Ligado: acelerador e freio seguem o gatilho em cerca de 255 passos finos. Desligado: os 46 e 85 passos do jogo original."},
             trigger_range::enabled(), [remember](int value) {
               trigger_range::set_enabled(value != 0);
               gt4::controls::set_pressure_scale(value != 0 ? gt4::controls::PressureScale::full : gt4::controls::PressureScale::stock);
               remember("trigger_full_range", on_off(value));
             }));
  const Text trigger_help{"How far the trigger moves before the game feels it.", "Quanto o gatilho anda antes de o jogo sentir."};
  const Text curve_help{"How the pressure grows with the trigger. Linear follows it; Quadratic and Cubic give finer control with a light press.",
                        "Como a pressão cresce com o gatilho. Linear segue o gatilho; Quadrática e Cúbica dão mais controle com pouca pressão."};
  dead_zone("r2", {"R2 dead zone", "Zona morta de R2"}, trigger_help);
  response("r2", {"R2 response", "Resposta de R2"}, curve_help);
  dead_zone("l2", {"L2 dead zone", "Zona morta de L2"}, trigger_help);
  response("l2", {"L2 response", "Resposta de L2"}, curve_help);
  if (controls.force_strength) {
    const auto set_force = controls.set_force_strength;
    Row row = slider("wheel_force", {"Force feedback", "Força do volante"},
                     {"How strongly the wheel pushes back. 100% is what the game asks for.",
                      "O quanto o volante resiste. 100% é a força que o jogo pede."},
                     static_cast<int>(std::lround(controls.force_strength() * 100.0)), 0, 200, 5, [remember, set_force](int value) {
                       set_force(value / 100.0);
                       remember("wheel_force", std::to_string(value));
                     });
    row.value_text = [](int value) { return std::to_string(value) + "%"; };
    add(std::move(row));
  }
}

}  // namespace

std::vector<Row> game_rows(const GameControls &controls) {
  std::vector<Row> rows;
  int page = kGamePage;
  const std::function<void(Row)> add = [&](Row row) {
    row.page = page;
    rows.push_back(std::move(row));
  };
  game_page(controls, add);
  page = kPicturePage;
  picture_page(controls, add);
  page = kControlsPage;
  controls_page(controls, add);
  return rows;
}

}  // namespace gt4::overlay_menu
