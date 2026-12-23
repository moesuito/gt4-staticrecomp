// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: a panel drawn on the CPU, blended over the finished picture. Backend-internal: this header includes Vulkan. One staging
// buffer per frame slot, one image, one quad; the performance HUD and the menu each own one. The image only receives the rows that
// changed.
#pragma once

#include <cstdint>
#include <vector>

#include "../hw_gs_vulkan_loader.hpp"

namespace gt4::hw::hud {

class PanelQuad {
public:
  struct Rows {
    int top = 0, count = 0;
  };

  // `slots`: the frame slots the backend records in turn.
  PanelQuad(VkPhysicalDevice physical, VkDevice device, std::uint32_t slots);
  ~PanelQuad();
  PanelQuad(const PanelQuad &) = delete;
  PanelQuad &operator=(const PanelQuad &) = delete;

  // Makes what a panel of this size needs. A new size or format destroys the old resources: no recorded command may still use them,
  // so the caller waits for the device before it changes the size. False: the panel cannot be drawn.
  bool prepare(VkFormat format, int width, int height);
  int width() const { return width_; }
  int height() const { return height_; }

  // Draws the panel with its top left corner at (left, top) of `target`, which is in TRANSFER_DST_OPTIMAL before and after. Recorded
  // outside a render pass. `pixels`: premultiplied 0xAABBGGRR, width() * height(). `changed`: the rows to send this time.
  bool record(VkCommandBuffer cmd, std::uint32_t slot, VkImage target, VkExtent2D extent, const std::uint32_t *pixels,
              std::vector<Rows> changed, int left, int top);

  // The swapchain and the pictures are going; the device is idle.
  void targets_gone() { destroy_targets(); }

private:
  struct Target {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
  };
  struct Staging {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    std::uint32_t *mapped = nullptr;
  };

  bool create_pipeline(VkFormat format);
  bool create_panel_resources();
  void destroy_pipeline();
  void destroy_panel_resources();
  void destroy_targets();
  Target *target_for(VkImage image, VkExtent2D extent);
  bool memory_type(std::uint32_t bits, VkMemoryPropertyFlags wanted, std::uint32_t &chosen) const;

  VkPhysicalDevice physical_;
  VkDevice device_;
  std::uint32_t slots_;
  int width_ = 0, height_ = 0;
  bool image_ready_ = false;
  VkFormat format_ = VK_FORMAT_UNDEFINED;
  VkRenderPass render_pass_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  VkSampler sampler_object_ = VK_NULL_HANDLE;
  VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
  VkDescriptorSet descriptor_set_ = VK_NULL_HANDLE;
  VkImage image_ = VK_NULL_HANDLE;
  VkDeviceMemory image_memory_ = VK_NULL_HANDLE;
  VkImageView image_view_ = VK_NULL_HANDLE;
  std::vector<Staging> staging_;
  std::vector<Target> targets_;
};

}  // namespace gt4::hw::hud
