// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// See hw_coregs3_course.hpp. Written from the Vulkan specification, clean room (decision 0070).
#include "hw_coregs3_course.hpp"

#include "../writeback/hw_gs_vulkan_device_table.hpp"
#include "../writeback/hw_gs_writeback_gpu.hpp"
#include "hw_shader_blobs.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

// Vulkan create-info structs are initialised with sType only (pNext defaults to null by the specification).
#pragma clang diagnostic ignored "-Wmissing-field-initializers"

namespace gt4::hw::coregs3 {
namespace {

using namespace gt4::coregs3::course;

// The shader writes CoreGS 2.0's vertices.
static_assert(sizeof(GpuCourseVertex) == sizeof(hwgs::gpu::GpuVertex));
static_assert(offsetof(hwgs::gpu::GpuVertex, rgba) == 8 && offsetof(hwgs::gpu::GpuVertex, q) == 12 &&
              offsetof(hwgs::gpu::GpuVertex, x) == 16 && offsetof(hwgs::gpu::GpuVertex, z) == 20 &&
              offsetof(hwgs::gpu::GpuVertex, u) == 24 && offsetof(hwgs::gpu::GpuVertex, fog) == 28);
static_assert(offsetof(GpuCourseDraw, clipped_count) == sizeof(VkDrawIndexedIndirectCommand));

constexpr std::uint32_t kBuffers = 6, kInputs = 3;  // bindings: items, input, constants | vertices, indices, draws

struct Buffer {
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkDeviceSize size = 0;
  void *mapped = nullptr;
};

struct Candidate {
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  std::uint32_t family = 0;
  std::string name;
};

bool create_instance(VkInstance &instance, std::string &error) {
  if (!vulkan_loader::load_loader(error)) return false;
  VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  application.pApplicationName = "gt4_coregs3_course";
  application.apiVersion = VK_API_VERSION_1_2;
  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo = &application;
  if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS) {
    error = "vkCreateInstance failed";
    return false;
  }
  std::vector<std::string> missing;
  if (!vulkan_loader::load_headless_entry_points(instance, missing)) {
    error = "Vulkan entry points are missing";
    return false;
  }
  return true;
}

std::vector<Candidate> list_devices(VkInstance instance) {
  std::uint32_t count = 0;
  vkEnumeratePhysicalDevices(instance, &count, nullptr);
  std::vector<VkPhysicalDevice> physical(count);
  vkEnumeratePhysicalDevices(instance, &count, physical.data());
  std::vector<Candidate> list;
  for (const VkPhysicalDevice device : physical) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device, &properties);
    if (properties.apiVersion < VK_API_VERSION_1_2) continue;
    std::uint32_t families = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &families, nullptr);
    std::vector<VkQueueFamilyProperties> family(families);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &families, family.data());
    for (std::uint32_t f = 0; f < families; ++f) {
      constexpr VkQueueFlags kWanted = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;  // the queue the game uses
      if ((family[f].queueFlags & kWanted) != kWanted || family[f].timestampValidBits == 0) continue;
      list.push_back({device, f, properties.deviceName});
      break;
    }
  }
  return list;
}

}  // namespace

const char *course_shader_name(CourseShader shader) noexcept { return shader == CourseShader::integer ? "integer" : "float unit"; }

struct CourseGpu::Impl {
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  std::string name;
  VkPhysicalDeviceLimits limits{};
  VkPhysicalDeviceFloatControlsProperties float_controls{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES};
  VkPhysicalDeviceMemoryProperties memory{};
  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer commands = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  VkQueryPool queries = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkDescriptorPool descriptors = VK_NULL_HANDLE;
  VkDescriptorSet set = VK_NULL_HANDLE;
  std::array<VkPipeline, 2> pipelines{};
  std::array<Buffer, kBuffers> buffers;  // device-local
  Buffer upload, readback;

  ~Impl() {
    if (device != VK_NULL_HANDLE) {
      vkDeviceWaitIdle(device);
      for (Buffer &buffer : buffers) destroy(buffer);
      destroy(upload);
      destroy(readback);
      for (const VkPipeline pipeline : pipelines)
        if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline, nullptr);
      if (descriptors != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, descriptors, nullptr);
      if (layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, layout, nullptr);
      if (set_layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
      if (queries != VK_NULL_HANDLE) vkDestroyQueryPool(device, queries, nullptr);
      if (fence != VK_NULL_HANDLE) vkDestroyFence(device, fence, nullptr);
      if (pool != VK_NULL_HANDLE) vkDestroyCommandPool(device, pool, nullptr);
      vkDestroyDevice(device, nullptr);
    }
    if (instance != VK_NULL_HANDLE) vkDestroyInstance(instance, nullptr);
  }

  void destroy(Buffer &buffer) {
    if (buffer.buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, buffer.buffer, nullptr);
    if (buffer.memory != VK_NULL_HANDLE) vkFreeMemory(device, buffer.memory, nullptr);
    buffer = {};
  }

  // Grows `buffer` to hold `size` bytes. `wanted` memory flags are required, `better` ones taken when a type has them.
  bool reserve(Buffer &buffer, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags wanted,
               VkMemoryPropertyFlags better, std::string &error) {
    if (buffer.size >= size) return true;
    destroy(buffer);
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    if (vkCreateBuffer(device, &info, nullptr, &buffer.buffer) != VK_SUCCESS) {
      error = "vkCreateBuffer failed";
      return false;
    }
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, buffer.buffer, &requirements);
    std::uint32_t type = UINT32_MAX;
    for (const VkMemoryPropertyFlags flags : {wanted | better, wanted})
      for (std::uint32_t i = 0; i < memory.memoryTypeCount && type == UINT32_MAX; ++i)
        if (((requirements.memoryTypeBits >> i) & 1u) != 0 && (memory.memoryTypes[i].propertyFlags & flags) == flags) type = i;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = type;
    if (type == UINT32_MAX || vkAllocateMemory(device, &allocation, nullptr, &buffer.memory) != VK_SUCCESS ||
        vkBindBufferMemory(device, buffer.buffer, buffer.memory, 0) != VK_SUCCESS) {
      error = "no memory for a buffer of " + std::to_string(size) + " bytes";
      return false;
    }
    if ((wanted & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0 &&
        vkMapMemory(device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped) != VK_SUCCESS) {
      error = "vkMapMemory failed";
      return false;
    }
    buffer.size = size;
    return true;
  }

  bool create_pipeline(CourseShader shader, std::string &error) {
    VkPipeline &pipeline = pipelines[static_cast<std::size_t>(shader)];
    if (pipeline != VK_NULL_HANDLE) return true;
    const bool integer = shader == CourseShader::integer;
    VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    code.pCode = integer ? hwgs::shaders::coregs3_course_integer_words : hwgs::shaders::coregs3_course_words;
    code.codeSize = 4 * (integer ? hwgs::shaders::coregs3_course_integer_word_count : hwgs::shaders::coregs3_course_word_count);
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &code, nullptr, &module) != VK_SUCCESS) {
      error = "vkCreateShaderModule failed";
      return false;
    }
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    info.layout = layout;
    const VkResult made = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(device, module, nullptr);
    if (made != VK_SUCCESS) error = "vkCreateComputePipelines failed";
    return made == VK_SUCCESS;
  }

  bool submit_and_wait(std::string &error) {
    if (vkEndCommandBuffer(commands) != VK_SUCCESS) {
      error = "vkEndCommandBuffer failed";
      return false;
    }
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    vkResetFences(device, 1, &fence);
    if (vkQueueSubmit(queue, 1, &submit, fence) != VK_SUCCESS ||
        vkWaitForFences(device, 1, &fence, VK_TRUE, 20'000'000'000ull) != VK_SUCCESS) {
      error = "the graphics card did not finish the work";
      return false;
    }
    return true;
  }

  bool begin(std::string &error) {
    VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkResetCommandBuffer(commands, 0) == VK_SUCCESS && vkBeginCommandBuffer(commands, &info) == VK_SUCCESS) return true;
    error = "vkBeginCommandBuffer failed";
    return false;
  }

  void barrier(VkPipelineStageFlags from, VkAccessFlags written, VkPipelineStageFlags to, VkAccessFlags read) {
    VkMemoryBarrier access{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    access.srcAccessMask = written;
    access.dstAccessMask = read;
    vkCmdPipelineBarrier(commands, from, to, 0, 1, &access, 0, nullptr, 0, nullptr);
  }
};

CourseGpu::CourseGpu() : impl_(std::make_unique<Impl>()) {}
CourseGpu::~CourseGpu() = default;

std::vector<std::string> CourseGpu::Devices(std::string &error) {
  std::vector<std::string> names;
  VkInstance instance = VK_NULL_HANDLE;
  if (create_instance(instance, error)) {
    for (const Candidate &candidate : list_devices(instance)) names.push_back(candidate.name);
    if (names.empty()) error = "no Vulkan 1.2 device with a compute queue";
  }
  if (instance != VK_NULL_HANDLE && vkDestroyInstance != nullptr) vkDestroyInstance(instance, nullptr);
  return names;
}

bool CourseGpu::Create(std::size_t device, std::string &error) {
  Impl &s = *impl_;
  if (!create_instance(s.instance, error)) return false;
  const std::vector<Candidate> list = list_devices(s.instance);
  if (device >= list.size()) {
    error = "there is no such device";
    return false;
  }
  s.physical = list[device].physical;
  s.name = list[device].name;
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(s.physical, &properties);
  s.limits = properties.limits;
  if (s.limits.maxPerStageDescriptorStorageBuffers < kBuffers) {
    error = "the device has fewer than six storage buffers per shader";
    return false;
  }
  const auto properties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
      vulkan_loader::instance_proc(s.instance, "vkGetPhysicalDeviceProperties2"));
  if (properties2 != nullptr) {
    VkPhysicalDeviceProperties2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    query.pNext = &s.float_controls;
    properties2(s.physical, &query);
  }

  const float priority = 1.0f;
  VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queue.queueFamilyIndex = list[device].family;
  queue.queueCount = 1;
  queue.pQueuePriorities = &priority;
  VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};  // no feature and no extension is needed
  info.queueCreateInfoCount = 1;
  info.pQueueCreateInfos = &queue;
  std::vector<std::string> missing;
  if (vkCreateDevice(s.physical, &info, nullptr, &s.device) != VK_SUCCESS ||
      !vulkan_device::load_device_entry_points(s.instance, missing)) {
    error = "the Vulkan device could not be created";
    return false;
  }
  vkGetDeviceQueue(s.device, list[device].family, 0, &s.queue);
  vkGetPhysicalDeviceMemoryProperties(s.physical, &s.memory);

  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pool.queueFamilyIndex = list[device].family;
  VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkQueryPoolCreateInfo queries{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
  queries.queryType = VK_QUERY_TYPE_TIMESTAMP;
  queries.queryCount = 2;
  std::array<VkDescriptorSetLayoutBinding, kBuffers> bindings{};
  for (std::uint32_t i = 0; i < kBuffers; ++i)
    bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo set_layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  set_layout.bindingCount = kBuffers;
  set_layout.pBindings = bindings.data();
  bool ok = vkCreateCommandPool(s.device, &pool, nullptr, &s.pool) == VK_SUCCESS &&
            vkCreateFence(s.device, &fence, nullptr, &s.fence) == VK_SUCCESS &&
            vkCreateQueryPool(s.device, &queries, nullptr, &s.queries) == VK_SUCCESS &&
            vkCreateDescriptorSetLayout(s.device, &set_layout, nullptr, &s.set_layout) == VK_SUCCESS;
  if (ok) {
    VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    commands.commandPool = s.pool;
    commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commands.commandBufferCount = 1;
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(std::uint32_t)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &s.set_layout;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kBuffers};
    VkDescriptorPoolCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    descriptors.maxSets = 1;
    descriptors.poolSizeCount = 1;
    descriptors.pPoolSizes = &size;
    ok = vkAllocateCommandBuffers(s.device, &commands, &s.commands) == VK_SUCCESS &&
         vkCreatePipelineLayout(s.device, &layout, nullptr, &s.layout) == VK_SUCCESS &&
         vkCreateDescriptorPool(s.device, &descriptors, nullptr, &s.descriptors) == VK_SUCCESS;
  }
  if (ok) {
    VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    set.descriptorPool = s.descriptors;
    set.descriptorSetCount = 1;
    set.pSetLayouts = &s.set_layout;
    ok = vkAllocateDescriptorSets(s.device, &set, &s.set) == VK_SUCCESS;
  }
  if (!ok) error = "a Vulkan object could not be created";
  return ok;
}

const std::string &CourseGpu::DeviceName() const { return impl_->name; }

bool CourseGpu::FloatUnitExact() const {
  return impl_->float_controls.shaderRoundingModeRTEFloat32 == VK_TRUE &&
         impl_->float_controls.shaderSignedZeroInfNanPreserveFloat32 == VK_TRUE;
}

std::string CourseGpu::FloatControls() const {
  const VkPhysicalDeviceFloatControlsProperties &f = impl_->float_controls;
  const auto say = [](const char *name, VkBool32 value) { return std::string(name) + (value == VK_TRUE ? " yes" : " no"); };
  return "32-bit floats: " + say("round to nearest", f.shaderRoundingModeRTEFloat32) + ", " +
         say("signed zero and infinity kept", f.shaderSignedZeroInfNanPreserveFloat32) + ", " +
         say("denormals kept", f.shaderDenormPreserveFloat32) + ", " + say("denormals cleared", f.shaderDenormFlushToZeroFloat32);
}

bool CourseGpu::Run(const GpuCourseBatch &batch, CourseShader shader, GpuCourseOutput &output, std::string &error,
                    std::uint32_t repeat, CourseTiming *timing) {
  Impl &s = *impl_;
  const bool triangle_list = !batch.items.empty() && (batch.items.front().flags & kTriangleList) != 0;
  output.vertices.resize(triangle_list ? batch.index_places : batch.vertices.size());
  output.indices.resize(batch.index_places);
  output.draws.resize(batch.items.size());
  if (batch.items.empty()) return true;
  if (!s.create_pipeline(shader, error)) return false;

  const std::array<const void *, kInputs> inputs{batch.items.data(), batch.vertices.data(), batch.constants.data()};
  const std::array<void *, kBuffers - kInputs> outputs{output.vertices.data(), output.indices.data(), output.draws.data()};
  const std::array<VkDeviceSize, kBuffers> bytes{
      batch.items.size() * sizeof(GpuCourseItem),      batch.vertices.size() * sizeof(GpuCourseInput),
      batch.constants.size() * sizeof(CourseConstants), output.vertices.size() * sizeof(GpuCourseVertex),
      output.indices.size() * sizeof(std::uint32_t),   output.draws.size() * sizeof(GpuCourseDraw)};
  VkDeviceSize input_bytes = 0, output_bytes = 0;
  std::array<VkDescriptorBufferInfo, kBuffers> infos{};
  std::array<VkWriteDescriptorSet, kBuffers> writes{};
  for (std::uint32_t i = 0; i < kBuffers; ++i) {
    (i < kInputs ? input_bytes : output_bytes) += bytes[i];
    if (bytes[i] > s.limits.maxStorageBufferRange) {
      error = "the batch is larger than a storage buffer of this device";
      return false;
    }
    if (!s.reserve(s.buffers[i], bytes[i],
                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, error))
      return false;
    infos[i] = {s.buffers[i].buffer, 0, bytes[i]};
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].dstSet = s.set;
    writes[i].dstBinding = i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[i].pBufferInfo = &infos[i];
  }
  constexpr VkMemoryPropertyFlags kHost = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  if (!s.reserve(s.upload, input_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, kHost, 0, error) ||
      !s.reserve(s.readback, output_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, kHost, VK_MEMORY_PROPERTY_HOST_CACHED_BIT, error))
    return false;
  vkUpdateDescriptorSets(s.device, kBuffers, writes.data(), 0, nullptr);

  if (!s.begin(error)) return false;
  VkDeviceSize at = 0;
  for (std::uint32_t i = 0; i < kInputs; ++i) {
    std::memcpy(static_cast<std::uint8_t *>(s.upload.mapped) + at, inputs[i], static_cast<std::size_t>(bytes[i]));
    const VkBufferCopy region{at, 0, bytes[i]};
    vkCmdCopyBuffer(s.commands, s.upload.buffer, s.buffers[i].buffer, 1, &region);
    at += bytes[i];
  }
  s.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);

  for (std::uint32_t round = 0; round < std::max(repeat, 1u); ++round) {
    if (round != 0 && !s.begin(error)) return false;
    vkCmdResetQueryPool(s.commands, s.queries, 0, 2);
    vkCmdBindPipeline(s.commands, VK_PIPELINE_BIND_POINT_COMPUTE, s.pipelines[static_cast<std::size_t>(shader)]);
    vkCmdBindDescriptorSets(s.commands, VK_PIPELINE_BIND_POINT_COMPUTE, s.layout, 0, 1, &s.set, 0, nullptr);
    vkCmdWriteTimestamp(s.commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, s.queries, 0);
    // One workgroup per item, in as many dispatches as the device's limit asks for.
    const std::uint32_t items = static_cast<std::uint32_t>(batch.items.size());
    for (std::uint32_t first = 0; first < items;) {
      const std::uint32_t groups = std::min(items - first, s.limits.maxComputeWorkGroupCount[0]);
      vkCmdPushConstants(s.commands, s.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof first, &first);
      vkCmdDispatch(s.commands, groups, 1, 1);
      first += groups;
    }
    vkCmdWriteTimestamp(s.commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, s.queries, 1);
    if (round + 1 >= repeat) {
      s.barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
      at = 0;
      for (std::uint32_t i = kInputs; i < kBuffers; ++i) {
        const VkBufferCopy region{0, at, bytes[i]};
        vkCmdCopyBuffer(s.commands, s.buffers[i].buffer, s.readback.buffer, 1, &region);
        at += bytes[i];
      }
      s.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
    }
    if (!s.submit_and_wait(error)) return false;
    if (timing != nullptr) {
      std::array<std::uint64_t, 2> ticks{};
      if (vkGetQueryPoolResults(s.device, s.queries, 0, 2, sizeof ticks, ticks.data(), sizeof(std::uint64_t),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) != VK_SUCCESS) {
        error = "the timestamps could not be read";
        return false;
      }
      timing->dispatch_ms.push_back(static_cast<double>(ticks[1] - ticks[0]) * s.limits.timestampPeriod / 1.0e6);
    }
  }
  if (timing != nullptr) {
    timing->input_bytes = input_bytes;
    timing->output_bytes = output_bytes;
  }
  at = 0;
  for (std::uint32_t i = kInputs; i < kBuffers; ++i) {
    std::memcpy(outputs[i - kInputs], static_cast<const std::uint8_t *>(s.readback.mapped) + at, static_cast<std::size_t>(bytes[i]));
    at += bytes[i];
  }
  return true;
}

bool CourseCheck::Add(const CourseConstants &constants, const CourseStub &stub, std::span<const CourseVertexInput> vertices,
                      std::span<const std::uint32_t> strips, std::uint32_t xy_offset, std::string &error) {
  CourseResult result;
  if (!run_course_program(constants, stub, vertices, strips, result, error) ||
      !batch_.append(constants, stub, vertices, strips, xy_offset, error))
    return false;
  expected_.push_back(std::move(result));
  return batch_.items.size() < 4096 || Finish(error);
}

bool CourseCheck::Add(const CourseItemRead &item, std::string &error) {
  CourseResult result;
  if (!run_course_record(item.record, item.payload(), result, error)) return false;
  append_course_record(batch_, item.record, item.payload(), {});
  expected_.push_back(std::move(result));
  return batch_.items.size() < 4096 || Finish(error);
}

bool CourseCheck::Finish(std::string &error) {
  if (!gpu_.Run(batch_, shader_, output_, error)) return false;
  for (std::size_t i = 0; i < batch_.items.size(); ++i) compare_course_item(batch_, i, output_, expected_[i], fields, first_difference);
  batch_.clear();
  expected_.clear();
  return true;
}

}  // namespace gt4::hw::coregs3
