// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: see hw_shape_layer.hpp.
#include "hw_shape_layer.hpp"

// Vulkan create-info structs are initialised with sType only (pNext defaults to null by the spec).
#pragma clang diagnostic ignored "-Wmissing-field-initializers"

#include "../shaders/hw_shader_blobs.hpp"
#include "../writeback/hw_gs_vulkan_device_table.hpp"

#include <algorithm>
#include <cstring>

namespace gt4::hw::hud {
namespace {
constexpr VkFormat kBehindFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkDeviceSize kShapeBytes = gt4::overlay::kMaxShapes * sizeof(gt4::overlay::Shape);
constexpr VkDeviceSize kAtlasBytes = static_cast<VkDeviceSize>(gt4::overlay::Atlas::kSize) * gt4::overlay::Atlas::kSize;
}  // namespace

ShapeLayer::ShapeLayer(VkPhysicalDevice physical, VkDevice device, std::uint32_t slots) : physical_(physical), device_(device), slots_(slots) {}

ShapeLayer::~ShapeLayer() {
  targets_gone();
  destroy_behind();
  destroy_pipeline();
  destroy_image(atlas_);
  for (std::vector<Buffer> *buffers : {&shapes_, &atlas_staging_}) {
    for (Buffer &buffer : *buffers) {
      if (buffer.buffer != VK_NULL_HANDLE) vkDestroyBuffer(device_, buffer.buffer, nullptr);
      if (buffer.memory != VK_NULL_HANDLE) vkFreeMemory(device_, buffer.memory, nullptr);
    }
  }
  if (pipeline_layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
  if (set_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
  if (sampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, sampler_, nullptr);
}

bool ShapeLayer::memory_type(std::uint32_t bits, VkMemoryPropertyFlags wanted, std::uint32_t &chosen) const {
  VkPhysicalDeviceMemoryProperties props{};
  gt4_hwd_vkGetPhysicalDeviceMemoryProperties(physical_, &props);
  for (std::uint32_t i = 0; i < props.memoryTypeCount; ++i) {
    if ((bits & (1u << i)) && (props.memoryTypes[i].propertyFlags & wanted) == wanted) {
      chosen = i;
      return true;
    }
  }
  return false;
}

bool ShapeLayer::make_buffer(VkDeviceSize bytes, VkBufferUsageFlags usage, Buffer &buffer) {
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = bytes;
  info.usage = usage;
  info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(device_, &info, nullptr, &buffer.buffer) != VK_SUCCESS) return false;
  VkMemoryRequirements needs{};
  vkGetBufferMemoryRequirements(device_, buffer.buffer, &needs);
  VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocate.allocationSize = needs.size;
  return memory_type(needs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, allocate.memoryTypeIndex) &&
         vkAllocateMemory(device_, &allocate, nullptr, &buffer.memory) == VK_SUCCESS &&
         vkBindBufferMemory(device_, buffer.buffer, buffer.memory, 0) == VK_SUCCESS &&
         vkMapMemory(device_, buffer.memory, 0, bytes, 0, &buffer.mapped) == VK_SUCCESS;
}

bool ShapeLayer::make_image(VkFormat format, std::uint32_t width, std::uint32_t height, std::uint32_t levels, VkImageUsageFlags usage, Image &image) {
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {width, height, 1};
  info.mipLevels = levels;
  info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  image.ready = false;
  if (vkCreateImage(device_, &info, nullptr, &image.image) != VK_SUCCESS) return false;
  VkMemoryRequirements needs{};
  vkGetImageMemoryRequirements(device_, image.image, &needs);
  VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocate.allocationSize = needs.size;
  if (!memory_type(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, allocate.memoryTypeIndex) ||
      vkAllocateMemory(device_, &allocate, nullptr, &image.memory) != VK_SUCCESS ||
      vkBindImageMemory(device_, image.image, image.memory, 0) != VK_SUCCESS) {
    return false;
  }
  VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view.image = image.image;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = format;
  view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, levels - 1, 1, 0, 1};  // the smallest level: the only one of the atlas
  return vkCreateImageView(device_, &view, nullptr, &image.view) == VK_SUCCESS;
}

void ShapeLayer::destroy_image(Image &image) {
  if (image.view != VK_NULL_HANDLE) vkDestroyImageView(device_, image.view, nullptr);
  if (image.image != VK_NULL_HANDLE) vkDestroyImage(device_, image.image, nullptr);
  if (image.memory != VK_NULL_HANDLE) vkFreeMemory(device_, image.memory, nullptr);
  image = {};
}

bool ShapeLayer::make_fixed() {
  VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  sampler.magFilter = VK_FILTER_LINEAR;
  sampler.minFilter = VK_FILTER_LINEAR;
  sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  if (vkCreateSampler(device_, &sampler, nullptr, &sampler_) != VK_SUCCESS) return false;

  VkDescriptorSetLayoutBinding bindings[3] = {};
  for (std::uint32_t index = 0; index < 3; ++index) {
    bindings[index].binding = index;
    bindings[index].descriptorType = index == 0 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[index].descriptorCount = 1;
    bindings[index].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | (index == 0 ? VK_SHADER_STAGE_VERTEX_BIT : VkShaderStageFlags{0});
  }
  VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  set_info.bindingCount = 3;
  set_info.pBindings = bindings;
  if (vkCreateDescriptorSetLayout(device_, &set_info, nullptr, &set_layout_) != VK_SUCCESS) return false;
  const VkPushConstantRange constants{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 2 * sizeof(float)};
  VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layout_info.setLayoutCount = 1;
  layout_info.pSetLayouts = &set_layout_;
  layout_info.pushConstantRangeCount = 1;
  layout_info.pPushConstantRanges = &constants;
  if (vkCreatePipelineLayout(device_, &layout_info, nullptr, &pipeline_layout_) != VK_SUCCESS) return false;

  shapes_.assign(slots_, Buffer{});
  atlas_staging_.assign(slots_, Buffer{});
  for (std::uint32_t slot = 0; slot < slots_; ++slot) {
    if (!make_buffer(kShapeBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, shapes_[slot]) ||
        !make_buffer(kAtlasBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, atlas_staging_[slot])) {
      return false;
    }
  }
  constexpr std::uint32_t size = static_cast<std::uint32_t>(gt4::overlay::Atlas::kSize);
  return make_image(VK_FORMAT_R8_UNORM, size, size, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, atlas_);
}

bool ShapeLayer::make_pipeline(VkFormat format) {
  VkAttachmentDescription attachment{};
  attachment.format = format;
  attachment.samples = VK_SAMPLE_COUNT_1_BIT;
  attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachment.initialLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  attachment.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  VkAttachmentReference colour{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount = 1;
  subpass.pColorAttachments = &colour;
  // After the picture's blit, and before the barrier that hands the picture on.
  VkSubpassDependency dependencies[2] = {};
  dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
  dependencies[0].dstSubpass = 0;
  dependencies[0].srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
  dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependencies[0].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  dependencies[1].srcSubpass = 0;
  dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
  dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependencies[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
  dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  dependencies[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  VkRenderPassCreateInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  pass.attachmentCount = 1;
  pass.pAttachments = &attachment;
  pass.subpassCount = 1;
  pass.pSubpasses = &subpass;
  pass.dependencyCount = 2;
  pass.pDependencies = dependencies;
  if (vkCreateRenderPass(device_, &pass, nullptr, &render_pass_) != VK_SUCCESS) return false;

  VkShaderModuleCreateInfo vertex_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  vertex_info.codeSize = hwgs::shaders::menu_shapes_vertex_word_count * sizeof(std::uint32_t);
  vertex_info.pCode = hwgs::shaders::menu_shapes_vertex_words;
  VkShaderModuleCreateInfo fragment_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  fragment_info.codeSize = hwgs::shaders::menu_shapes_fragment_word_count * sizeof(std::uint32_t);
  fragment_info.pCode = hwgs::shaders::menu_shapes_fragment_words;
  VkShaderModule vertex = VK_NULL_HANDLE, fragment = VK_NULL_HANDLE;
  bool made = vkCreateShaderModule(device_, &vertex_info, nullptr, &vertex) == VK_SUCCESS &&
              vkCreateShaderModule(device_, &fragment_info, nullptr, &fragment) == VK_SUCCESS;
  if (made) {
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vertices{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;  // the shader's output is premultiplied
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blending.attachmentCount = 1;
    blending.pAttachments = &blend;
    const VkDynamicState dynamic_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertices;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = pipeline_layout_;
    info.renderPass = render_pass_;
    made = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_) == VK_SUCCESS;
  }
  if (vertex != VK_NULL_HANDLE) vkDestroyShaderModule(device_, vertex, nullptr);
  if (fragment != VK_NULL_HANDLE) vkDestroyShaderModule(device_, fragment, nullptr);
  format_ = format;
  return made;
}

void ShapeLayer::destroy_pipeline() {
  if (pipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, pipeline_, nullptr);
  if (render_pass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, render_pass_, nullptr);
  pipeline_ = VK_NULL_HANDLE;
  render_pass_ = VK_NULL_HANDLE;
  format_ = VK_FORMAT_UNDEFINED;
}

bool ShapeLayer::make_behind(VkExtent2D extent) {
  extent_ = extent;
  // At least 4 texels a side, so that every level exists.
  const std::uint32_t width = std::max(extent.width / 4, 4u), height = std::max(extent.height / 4, 4u);
  if (!make_image(kBehindFormat, width, height, kBehindLevels,
                  VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, behind_)) {
    return false;
  }
  const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, slots_}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * slots_}};
  VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pool.maxSets = slots_;
  pool.poolSizeCount = 2;
  pool.pPoolSizes = sizes;
  if (vkCreateDescriptorPool(device_, &pool, nullptr, &pool_) != VK_SUCCESS) return false;
  const std::vector<VkDescriptorSetLayout> layouts(slots_, set_layout_);
  VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocate.descriptorPool = pool_;
  allocate.descriptorSetCount = slots_;
  allocate.pSetLayouts = layouts.data();
  sets_.assign(slots_, VK_NULL_HANDLE);
  if (vkAllocateDescriptorSets(device_, &allocate, sets_.data()) != VK_SUCCESS) return false;
  for (std::uint32_t slot = 0; slot < slots_; ++slot) {
    const VkDescriptorBufferInfo shapes{shapes_[slot].buffer, 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo images[2] = {{sampler_, atlas_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                             {sampler_, behind_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet writes[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    writes[0].dstSet = writes[1].dstSet = sets_[slot];
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].pBufferInfo = &shapes;
    writes[1].dstBinding = 1;  // and 2: consecutive bindings of the same type
    writes[1].descriptorCount = 2;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = images;
    vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
  }
  return true;
}

void ShapeLayer::destroy_behind() {
  if (pool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, pool_, nullptr);
  pool_ = VK_NULL_HANDLE;
  sets_.clear();
  destroy_image(behind_);
  extent_ = {};
}

void ShapeLayer::targets_gone() {
  for (Target &target : targets_) {
    if (target.framebuffer != VK_NULL_HANDLE) vkDestroyFramebuffer(device_, target.framebuffer, nullptr);
    if (target.view != VK_NULL_HANDLE) vkDestroyImageView(device_, target.view, nullptr);
  }
  targets_.clear();
}

ShapeLayer::Target *ShapeLayer::target_for(VkImage image) {
  for (Target &target : targets_)
    if (target.image == image) return &target;
  Target target;
  target.image = image;
  VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view.image = image;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = format_;
  view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  if (vkCreateImageView(device_, &view, nullptr, &target.view) != VK_SUCCESS) return nullptr;
  VkFramebufferCreateInfo framebuffer{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
  framebuffer.renderPass = render_pass_;
  framebuffer.attachmentCount = 1;
  framebuffer.pAttachments = &target.view;
  framebuffer.width = extent_.width;
  framebuffer.height = extent_.height;
  framebuffer.layers = 1;
  if (vkCreateFramebuffer(device_, &framebuffer, nullptr, &target.framebuffer) != VK_SUCCESS) {
    vkDestroyImageView(device_, target.view, nullptr);
    return nullptr;
  }
  targets_.push_back(target);
  return &targets_.back();
}

bool ShapeLayer::must_wait(VkFormat format, VkExtent2D extent) const {
  return fixed_made_ && (format != format_ || extent.width != extent_.width || extent.height != extent_.height);
}

bool ShapeLayer::prepare(VkFormat format, VkExtent2D extent) {
  if (!fixed_made_) {
    if (!make_fixed()) return false;
    fixed_made_ = true;
  }
  if (format != format_) {
    targets_gone();
    destroy_pipeline();
    if (!make_pipeline(format)) return false;
  }
  if (extent.width != extent_.width || extent.height != extent_.height) {
    targets_gone();
    destroy_behind();
    if (!make_behind(extent)) return false;
  }
  return true;
}

// Every step here is a copy, a blit or a fragment read, so one pair of broad masks serves them all.
void ShapeLayer::barrier(VkCommandBuffer cmd, VkImage image, std::uint32_t level, std::uint32_t levels, VkImageLayout from, VkImageLayout to) {
  constexpr VkPipelineStageFlags stages = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  VkImageMemoryBarrier info{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  info.oldLayout = from;
  info.newLayout = to;
  info.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  info.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  info.image = image;
  info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, levels, 0, 1};
  info.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  info.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(cmd, stages, stages, 0, 0, nullptr, 0, nullptr, 1, &info);
}

void ShapeLayer::send_atlas(VkCommandBuffer cmd, std::uint32_t slot, const gt4::overlay::Atlas &atlas) {
  if (atlas_.ready && atlas_revision_ == atlas.revision) return;
  std::memcpy(atlas_staging_[slot].mapped, atlas.texels.data(), kAtlasBytes);
  barrier(cmd, atlas_.image, 0, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkBufferImageCopy copy{};
  copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.imageExtent = {static_cast<std::uint32_t>(gt4::overlay::Atlas::kSize), static_cast<std::uint32_t>(gt4::overlay::Atlas::kSize), 1};
  gt4_hwd_vkCmdCopyBufferToImage(cmd, atlas_staging_[slot].buffer, atlas_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
  barrier(cmd, atlas_.image, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  atlas_.ready = true;
  atlas_revision_ = atlas.revision;
}

void ShapeLayer::shrink_picture(VkCommandBuffer cmd, const Picture &picture) {
  barrier(cmd, behind_.image, 0, kBehindLevels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  const VkClearColorValue black{};
  const VkImageSubresourceRange everything{VK_IMAGE_ASPECT_COLOR_BIT, 0, kBehindLevels, 0, 1};
  vkCmdClearColorImage(cmd, behind_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &everything);
  std::int32_t width = static_cast<std::int32_t>(std::max(extent_.width / 4, 4u)), height = static_cast<std::int32_t>(std::max(extent_.height / 4, 4u));
  if (picture.image != VK_NULL_HANDLE) {
    barrier(cmd, behind_.image, 0, kBehindLevels, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const auto small = [](std::int32_t at, std::int32_t limit) { return std::clamp(at / 4, 0, limit); };
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, picture.level, 0, 1};
    blit.srcOffsets[1] = {static_cast<std::int32_t>(picture.width), static_cast<std::int32_t>(picture.height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[0] = {small(picture.left, width), small(picture.top, height), 0};
    blit.dstOffsets[1] = {small(picture.right, width), small(picture.bottom, height), 1};
    gt4_hwd_vkCmdBlitImage(cmd, picture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, behind_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                           VK_FILTER_LINEAR);
    for (std::uint32_t level = 1; level < kBehindLevels; ++level) {
      barrier(cmd, behind_.image, level - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      VkImageBlit half{};
      half.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
      half.srcOffsets[1] = {width, height, 1};
      half.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
      half.dstOffsets[1] = {width / 2, height / 2, 1};
      gt4_hwd_vkCmdBlitImage(cmd, behind_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, behind_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &half,
                             VK_FILTER_LINEAR);
      width /= 2;
      height /= 2;
    }
  }
  barrier(cmd, behind_.image, kBehindLevels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

bool ShapeLayer::record(VkCommandBuffer cmd, std::uint32_t slot, VkImage target_image, const gt4::overlay::Surface::Frame &frame, const Picture &picture) {
  const Target *target = target_for(target_image);
  if (target == nullptr || slot >= slots_) return false;
  const std::size_t count = std::min(frame.shapes.size(), gt4::overlay::kMaxShapes);
  if (count == 0) return true;
  std::memcpy(shapes_[slot].mapped, frame.shapes.data(), count * sizeof(gt4::overlay::Shape));
  send_atlas(cmd, slot, frame.atlas);
  shrink_picture(cmd, picture);

  VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  begin.renderPass = render_pass_;
  begin.framebuffer = target->framebuffer;
  begin.renderArea.extent = extent_;
  vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1, &sets_[slot], 0, nullptr);
  const float window[2] = {static_cast<float>(extent_.width), static_cast<float>(extent_.height)};
  const VkViewport viewport{0.0f, 0.0f, window[0], window[1], 0.0f, 1.0f};
  vkCmdSetViewport(cmd, 0, 1, &viewport);
  vkCmdSetScissor(cmd, 0, 1, &begin.renderArea);
  vkCmdPushConstants(cmd, pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof window, window);
  vkCmdDraw(cmd, 4, static_cast<std::uint32_t>(count), 0, 0);
  vkCmdEndRenderPass(cmd);
  return true;
}

}  // namespace gt4::hw::hud
