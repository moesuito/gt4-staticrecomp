// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
//
// TASK-218: draws the menu's shapes (native/overlay_shapes.hpp) over the finished picture, with the picture itself, small and blurred,
// behind the glass ones. Backend-internal: this header includes Vulkan. Nothing is made before the menu first opens.
#pragma once

#include "../../overlay_surface.hpp"
#include "../hw_gs_vulkan_loader.hpp"

#include <cstdint>
#include <vector>

namespace gt4::hw::hud {

class ShapeLayer {
public:
  // `slots`: the frame slots the backend records in turn.
  ShapeLayer(VkPhysicalDevice physical, VkDevice device, std::uint32_t slots);
  ~ShapeLayer();
  ShapeLayer(const ShapeLayer &) = delete;
  ShapeLayer &operator=(const ShapeLayer &) = delete;

  // The picture as it was put into the target: `image` at `level` (TRANSFER_SRC_OPTIMAL), scaled into the rectangle.
  struct Picture {
    VkImage image = VK_NULL_HANDLE;
    std::uint32_t level = 0, width = 0, height = 0;
    std::int32_t left = 0, top = 0, right = 0, bottom = 0;
  };

  // True when prepare() would replace what a recorded command may still use: the caller waits for the device first.
  bool must_wait(VkFormat format, VkExtent2D extent) const;
  bool prepare(VkFormat format, VkExtent2D extent);

  // Draws `frame` into `target`, which is in TRANSFER_DST_OPTIMAL before and after. Recorded outside a render pass.
  bool record(VkCommandBuffer cmd, std::uint32_t slot, VkImage target, const gt4::overlay::Surface::Frame &frame, const Picture &picture);

  // The swapchain and the pictures are going; the device is idle.
  void targets_gone();

private:
  struct Target {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
  };
  struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void *mapped = nullptr;
  };
  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    bool ready = false;  // in SHADER_READ_ONLY_OPTIMAL
  };
  static constexpr std::uint32_t kBehindLevels = 3;  // a quarter, an eighth and a sixteenth of the window; the last is sampled

  bool make_fixed();                      // sampler, layouts, buffers, atlas
  bool make_pipeline(VkFormat format);    // render pass and pipeline
  bool make_behind(VkExtent2D extent);    // the small picture and the descriptor sets
  void destroy_pipeline();
  void destroy_behind();
  bool make_buffer(VkDeviceSize bytes, VkBufferUsageFlags usage, Buffer &buffer);
  bool make_image(VkFormat format, std::uint32_t width, std::uint32_t height, std::uint32_t levels, VkImageUsageFlags usage, Image &image);
  void destroy_image(Image &image);
  void barrier(VkCommandBuffer cmd, VkImage image, std::uint32_t level, std::uint32_t levels, VkImageLayout from, VkImageLayout to);
  void send_atlas(VkCommandBuffer cmd, std::uint32_t slot, const gt4::overlay::Atlas &atlas);
  void shrink_picture(VkCommandBuffer cmd, const Picture &picture);
  Target *target_for(VkImage image);
  bool memory_type(std::uint32_t bits, VkMemoryPropertyFlags wanted, std::uint32_t &chosen) const;

  VkPhysicalDevice physical_;
  VkDevice device_;
  std::uint32_t slots_;
  bool fixed_made_ = false;
  VkFormat format_ = VK_FORMAT_UNDEFINED;
  VkExtent2D extent_{};
  std::uint64_t atlas_revision_ = 0;
  VkSampler sampler_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
  VkRenderPass render_pass_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  std::vector<VkDescriptorSet> sets_;             // one per slot
  std::vector<Buffer> shapes_, atlas_staging_;    // one per slot
  Image atlas_, behind_;
  std::vector<Target> targets_;
};

}  // namespace gt4::hw::hud
