// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-135: see hw_hud_layer.hpp.
#include "hw_hud_layer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace gt4::hw::hud {
namespace {

constexpr double kTextPeriodMs = 500.0;
constexpr int kMarginPixels = 12;

// The text's height follows the window: 16 pixels on a 1080-line window.
int font_pixels_for(std::uint32_t window_height) {
  return std::clamp(static_cast<int>(std::lround(window_height / 1080.0 * 16.0)), 12, 44);
}

}  // namespace

Layer::Layer(VkPhysicalDevice physical, VkDevice device, std::uint32_t slots, void *window, std::string gpu_name, std::string scale, Mode mode)
    : quad_(physical, device, slots), window_(window), mode_(mode) {
  facts_.gpu_name = std::move(gpu_name);
  facts_.cpu_name = cpu_brand_string();
  facts_.scale = std::move(scale);
  sampler_ = std::make_unique<SystemSampler>(window_, [this](const SystemReading &reading) {
    const std::lock_guard<std::mutex> lock(mutex_);
    reading_ = reading;
  });
}

Layer::~Layer() { sampler_.reset(); }

double Layer::now_ms() const {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count();
}

void Layer::note_present() {
  const double now = now_ms();
  const std::lock_guard<std::mutex> lock(mutex_);
  times_.note_present(now);
}

bool Layer::ensure_resources(VkFormat format, VkExtent2D extent) {
  const int pixels = font_pixels_for(extent.height);
  if (!canvas_ || pixels != font_pixels_) {
    GlyphAtlas atlas = make_glyph_atlas(pixels);
    if (atlas.coverage.empty()) return false;
    // The number of lines is fixed for the session: the names and the mode decide it, not the readings.
    const std::size_t lines = hud_lines(mode_, report_line(report_status_, perf::ReportStatus::now_ms()), facts_, FrameWindow{}, SystemReading{}).size();
    canvas_ = std::make_unique<Canvas>(std::move(atlas), mode_ == Mode::full ? kColumns : kFpsColumns, lines, mode_ == Mode::full);
    font_pixels_ = pixels;
    next_text_ms_ = 0.0;
  }
  return quad_.prepare(format, canvas_->width(), canvas_->height());
}

void Layer::record(VkCommandBuffer cmd, std::uint32_t slot, VkImage target_image, VkFormat format, VkExtent2D extent) {
  if (failed_) return;
  if (!ensure_resources(format, extent)) {
    fail();
    return;
  }

  // The panel on the CPU: the graph on every presentation, the text at its own pace.
  const double now = now_ms();
  const auto record_start = std::chrono::steady_clock::now();
  const bool text_due = now >= next_text_ms_;
  SessionFacts facts = facts_;
  facts.output_width = extent.width;
  facts.output_height = extent.height;
  FrameWindow frames;
  SystemReading reading;
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (canvas_->has_graph()) times_.recent_intervals(intervals_, static_cast<std::size_t>(canvas_->graph_width()));
    if (text_due) {
      frames = times_.window(now);
      reading = reading_;
    }
  }
  if (text_due) {
    canvas_->draw_text(hud_lines(mode_, report_line(report_status_, perf::ReportStatus::now_ms()), facts, frames, reading));
    next_text_ms_ = now + kTextPeriodMs;
  }
  canvas_->draw_graph(intervals_);  // nothing for the FPS only panel

  std::vector<PanelQuad::Rows> changed;
  if (text_due) changed.push_back({canvas_->text_top(), canvas_->text_rows()});
  if (canvas_->has_graph()) changed.push_back({canvas_->graph_top(), canvas_->graph_rows()});

  // Over the picture, in the window's top right corner.
  const int panel_width = std::min(canvas_->width(), static_cast<int>(extent.width));
  const int panel_height = std::min(canvas_->height(), static_cast<int>(extent.height));
  const int left = std::max(0, static_cast<int>(extent.width) - panel_width - kMarginPixels);
  const int top = std::min(kMarginPixels, static_cast<int>(extent.height) - panel_height);
  if (!quad_.record(cmd, slot, target_image, extent, canvas_->pixels().data(), std::move(changed), left, top)) {
    fail();
    return;
  }
  record_us_ += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - record_start).count();
  if (++records_ % 1200 == 0) {
    std::fprintf(stderr, "[hud] panel: %llu presentations, %.1f us of processor per presentation\n",
                 static_cast<unsigned long long>(records_), record_us_ / static_cast<double>(records_));
  }
}

void Layer::fail() {
  failed_ = true;
  sampler_.reset();
  std::fprintf(stderr, "[hud] the performance HUD could not be set up; it stays off\n");
}

}  // namespace gt4::hw::hud
