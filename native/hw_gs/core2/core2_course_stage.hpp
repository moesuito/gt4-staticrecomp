// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-090 course cutover, step 3: VU1's track program as a compute stage of the CORE2 renderer (docs/COREGS3-COURSE-CUTOVER.md
// section 9). Written from the Vulkan specification, clean room (decision 0070).
//
// The items of a submission's draw batches are gathered in this recording's share of an input buffer. When the submission
// goes out, one dispatch in a command buffer of its own, first in the same vkQueueSubmit, turns them into vertices and
// indices, and the draws in the main command buffer read those. So a batch never ends the render pass to have its vertices
// made, and the draws need no barrier of their own: the one after the dispatch covers every later command of the queue.
//
// Included by core2_gpu.cpp only.
#pragma once

#include "../writeback/hw_gs_vulkan_device_table.hpp"

#include "../../coregs3/coregs3_course_batch.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace hwgs::core2 {

class CourseStage {
public:
  // Per recording. A race frame has about 1,300 items and 64,000 vertices, over several recordings.
  static constexpr std::uint32_t kItems = 4096, kVertices = 65536, kConstants = 2048;
  static constexpr std::uint32_t kIndices = 3 * kVertices;
  static constexpr std::uint32_t kBindings = 6;

  struct HostBuffer {  // the renderer's make_buffer result
    VkBuffer buffer = VK_NULL_HANDLE;
    void *mapped = nullptr;
  };
  struct Range {  // of one run of items, ready for vkCmdDrawIndexed
    std::uint32_t first_index = 0, index_count = 0;
  };
  // Where the CPU batch landed in this recording's share.
  struct Place {
    std::uint32_t item = 0, vertex = 0, index = 0;
  };

  static constexpr VkDeviceSize input_bytes() { return kItemBytes + kInputBytes + kConstantBytes; }
  static constexpr VkDeviceSize output_bytes() { return kVertexBytes + kIndexBytes + kDrawBytes; }

  bool ready() const { return pipeline_ != VK_NULL_HANDLE; }
  bool fits(const gt4::coregs3::course::GpuCourseBatch &batch) const {
    return items_ + batch.items.size() <= kItems && vertices_ + batch.vertices.size() <= kVertices &&
           constants_ + batch.constants.size() <= kConstants;
  }
  bool can_ever_fit(const gt4::coregs3::course::GpuCourseBatch &batch) const {
    return batch.items.size() <= kItems && batch.vertices.size() <= kVertices && batch.constants.size() <= kConstants;
  }

  // `input` is host visible and holds `slots` shares of input_bytes(); `output` is device local with output_bytes() each.
  bool create(VkDevice device, VkPipelineCache cache, VkShaderModule module, VkCommandPool pool, HostBuffer input, VkBuffer output,
              VkDeviceMemory output_memory, std::uint32_t slots, bool timestamps, std::string &error) {
    device_ = device;
    input_ = input;
    output_ = output;
    output_memory_ = output_memory;
    slots_.resize(slots);
    std::array<VkDescriptorSetLayoutBinding, kBindings> bindings{};
    for (std::uint32_t i = 0; i < kBindings; ++i)
      bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo set_layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set_layout.bindingCount = kBindings;
    set_layout.pBindings = bindings.data();
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kBindings * slots};
    VkDescriptorPoolCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    descriptors.maxSets = slots;
    descriptors.poolSizeCount = 1;
    descriptors.pPoolSizes = &size;
    bool ok = gt4_hwd_vkCreateDescriptorSetLayout(device, &set_layout, nullptr, &set_layout_) == VK_SUCCESS &&
              gt4_hwd_vkCreateDescriptorPool(device, &descriptors, nullptr, &pool_) == VK_SUCCESS;
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(std::uint32_t)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &set_layout_;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    ok = ok && gt4_hwd_vkCreatePipelineLayout(device, &layout, nullptr, &layout_) == VK_SUCCESS;
    if (ok && timestamps) {
      VkQueryPoolCreateInfo queries{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
      queries.queryType = VK_QUERY_TYPE_TIMESTAMP;
      queries.queryCount = 2 * slots;
      if (gt4_hwd_vkCreateQueryPool(device, &queries, nullptr, &queries_) != VK_SUCCESS) queries_ = VK_NULL_HANDLE;
    }
    for (std::uint32_t slot = 0; ok && slot < slots; ++slot) {
      VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
      commands.commandPool = pool;
      commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      commands.commandBufferCount = 1;
      VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
      set.descriptorPool = pool_;
      set.descriptorSetCount = 1;
      set.pSetLayouts = &set_layout_;
      ok = gt4_hw_vkAllocateCommandBuffers(device, &commands, &slots_[slot].commands) == VK_SUCCESS &&
           gt4_hwd_vkAllocateDescriptorSets(device, &set, &slots_[slot].set) == VK_SUCCESS;
      if (!ok) break;
      const VkDeviceSize in = slot * input_bytes(), out = slot * output_bytes();
      const std::array<VkDescriptorBufferInfo, kBindings> infos{{{input_.buffer, in, kItemBytes},
                                                                {input_.buffer, in + kItemBytes, kInputBytes},
                                                                {input_.buffer, in + kItemBytes + kInputBytes, kConstantBytes},
                                                                {output_, out, kVertexBytes},
                                                                {output_, out + kVertexBytes, kIndexBytes},
                                                                {output_, out + kVertexBytes + kIndexBytes, kDrawBytes}}};
      std::array<VkWriteDescriptorSet, kBindings> writes{};
      for (std::uint32_t i = 0; i < kBindings; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = slots_[slot].set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &infos[i];
      }
      gt4_hwd_vkUpdateDescriptorSets(device, kBindings, writes.data(), 0, nullptr);
    }
    if (ok) {
      VkComputePipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
      pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
      pipeline.stage.module = module;
      pipeline.stage.pName = "main";
      pipeline.layout = layout_;
      ok = gt4_hwd_vkCreateComputePipelines(device, cache, 1, &pipeline, nullptr, &pipeline_) == VK_SUCCESS;
    }
    if (!ok) error = "a Vulkan object of the course stage could not be created";
    return ok;
  }

  void destroy() {
    if (device_ == VK_NULL_HANDLE) return;
    if (pipeline_ != VK_NULL_HANDLE) gt4_hwd_vkDestroyPipeline(device_, pipeline_, nullptr);
    if (queries_ != VK_NULL_HANDLE) gt4_hwd_vkDestroyQueryPool(device_, queries_, nullptr);
    if (pool_ != VK_NULL_HANDLE) gt4_hwd_vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (output_ != VK_NULL_HANDLE) gt4_hwd_vkDestroyBuffer(device_, output_, nullptr);
    if (output_memory_ != VK_NULL_HANDLE) gt4_hwd_vkFreeMemory(device_, output_memory_, nullptr);
    *this = CourseStage{};
  }

  // The recording of `slot` starts empty.
  void begin(std::uint32_t slot) {
    slot_ = slot;
    items_ = vertices_ = constants_ = indices_ = 0;
  }

  // Copies the items of one draw batch into this recording's share (fits() first).
  Place append(const gt4::coregs3::course::GpuCourseBatch &batch) {
    const Place place{items_, vertices_, indices_};
    std::uint8_t *share = static_cast<std::uint8_t *>(input_.mapped) + slot_ * input_bytes();
    auto *items = reinterpret_cast<gt4::coregs3::course::GpuCourseItem *>(share) + items_;
    for (const gt4::coregs3::course::GpuCourseItem &item : batch.items) {
      gt4::coregs3::course::GpuCourseItem placed = item;
      placed.first_vertex += vertices_;
      placed.constants += constants_;
      placed.first_index += indices_;
      std::memcpy(items++, &placed, sizeof placed);
    }
    std::memcpy(share + kItemBytes + vertices_ * sizeof(gt4::coregs3::course::GpuCourseInput), batch.vertices.data(),
                batch.vertices.size() * sizeof(gt4::coregs3::course::GpuCourseInput));
    std::memcpy(share + kItemBytes + kInputBytes + constants_ * sizeof(gt4::coregs3::course::CourseConstants), batch.constants.data(),
                batch.constants.size() * sizeof(gt4::coregs3::course::CourseConstants));
    items_ += static_cast<std::uint32_t>(batch.items.size());
    vertices_ += static_cast<std::uint32_t>(batch.vertices.size());
    constants_ += static_cast<std::uint32_t>(batch.constants.size());
    indices_ += batch.index_places;
    return place;
  }

  // The dispatch of the recording's items, or VK_NULL_HANDLE without any: the first command buffer of the submission.
  VkCommandBuffer record(std::uint32_t max_groups, std::string &error) {
    if (items_ == 0) return VK_NULL_HANDLE;
    Slot &slot = slots_[slot_];
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (gt4_hw_vkResetCommandBuffer(slot.commands, 0) != VK_SUCCESS || gt4_hw_vkBeginCommandBuffer(slot.commands, &begin) != VK_SUCCESS) {
      error = "the course command buffer could not be started";
      return VK_NULL_HANDLE;
    }
    if (queries_ != VK_NULL_HANDLE) {
      gt4_hwd_vkCmdResetQueryPool(slot.commands, queries_, 2 * slot_, 2);
      gt4_hwd_vkCmdWriteTimestamp(slot.commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, queries_, 2 * slot_);
    }
    gt4_hwd_vkCmdBindPipeline(slot.commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    gt4_hwd_vkCmdBindDescriptorSets(slot.commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &slot.set, 0, nullptr);
    for (std::uint32_t first = 0; first < items_;) {
      const std::uint32_t groups = items_ - first < max_groups ? items_ - first : max_groups;
      gt4_hwd_vkCmdPushConstants(slot.commands, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof first, &first);
      gt4_hwd_vkCmdDispatch(slot.commands, groups, 1, 1);
      first += groups;
    }
    VkMemoryBarrier made{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    made.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    made.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
    gt4_hw_vkCmdPipelineBarrier(slot.commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 1, &made, 0,
                                nullptr, 0, nullptr);
    if (queries_ != VK_NULL_HANDLE)
      gt4_hwd_vkCmdWriteTimestamp(slot.commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, queries_, 2 * slot_ + 1);
    if (gt4_hw_vkEndCommandBuffer(slot.commands) != VK_SUCCESS) {
      error = "the course command buffer could not be ended";
      return VK_NULL_HANDLE;
    }
    slot.timed = queries_ != VK_NULL_HANDLE;
    return slot.commands;
  }

  // GPU ticks of the dispatch of a finished submission; 0 without one.
  std::uint64_t take_ticks(std::uint32_t slot) {
    if (slot >= slots_.size() || !slots_[slot].timed) return 0;
    slots_[slot].timed = false;
    std::uint64_t ticks[2] = {};
    if (gt4_hwd_vkGetQueryPoolResults(device_, queries_, 2 * slot, 2, sizeof ticks, ticks, sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) !=
            VK_SUCCESS ||
        ticks[1] < ticks[0])
      return 0;
    return ticks[1] - ticks[0];
  }

  // The vertex and index buffers of this recording's share; the indices count from its first vertex.
  void bind(VkCommandBuffer commands) const {
    const VkDeviceSize vertices = slot_ * output_bytes(), indices = vertices + kVertexBytes;
    gt4_hwd_vkCmdBindVertexBuffers(commands, 0, 1, &output_, &vertices);
    gt4_hwd_vkCmdBindIndexBuffer(commands, output_, indices, VK_INDEX_TYPE_UINT32);
  }

private:
  using Item = gt4::coregs3::course::GpuCourseItem;
  // Every part is a multiple of 4 KiB, more than any storage buffer offset rule (256 bytes at most).
  static constexpr VkDeviceSize kItemBytes = kItems * sizeof(Item);
  static constexpr VkDeviceSize kInputBytes = kVertices * sizeof(gt4::coregs3::course::GpuCourseInput);
  static constexpr VkDeviceSize kConstantBytes = kConstants * sizeof(gt4::coregs3::course::CourseConstants);
  static constexpr VkDeviceSize kVertexBytes = kVertices * sizeof(gt4::coregs3::course::GpuCourseVertex);
  static constexpr VkDeviceSize kIndexBytes = kIndices * sizeof(std::uint32_t);
  static constexpr VkDeviceSize kDrawBytes = kItems * sizeof(gt4::coregs3::course::GpuCourseDraw);
  static_assert(kItemBytes % 4096 == 0 && kInputBytes % 4096 == 0 && kConstantBytes % 4096 == 0 && kVertexBytes % 4096 == 0 &&
                kIndexBytes % 4096 == 0 && kDrawBytes % 4096 == 0);

  struct Slot {
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    bool timed = false;
  };
  VkDevice device_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  VkQueryPool queries_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  HostBuffer input_;
  VkBuffer output_ = VK_NULL_HANDLE;
  VkDeviceMemory output_memory_ = VK_NULL_HANDLE;
  std::vector<Slot> slots_;
  std::uint32_t slot_ = 0;
  std::uint32_t items_ = 0, vertices_ = 0, constants_ = 0, indices_ = 0;
};

}  // namespace hwgs::core2
