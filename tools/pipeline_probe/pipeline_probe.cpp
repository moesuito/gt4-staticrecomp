// MIT License. Copyright (c) 2026 GT4Recomp contributors.
//
// Compiles ONE CoreGS 2.0 graphics pipeline variant in a process of its own, so that a driver that ends the process inside
// vkCreateGraphicsPipelines can be studied variant by variant (docs/AMD-PIPELINE-CRASH.md). The device features, the
// descriptor and pipeline layouts, the render pass and the fixed-function state are those of core2_gpu.cpp make_graphics /
// hw_gs_backend.cpp for an interlock or plain draw (rop = 0). No pipeline cache is passed.
//
//   pipeline_probe --vert <spv> --frag <spv> [--no-interlock] [--spec <id>=<hex>]... [--disable-optimization]
//
// Output, one line: `ok <ms>`, `fail <VkResult> <ms>` or `crash <code> <module>+<offset>`.
// Exit code: 0 compiled, 1 the driver returned an error, 2 bad usage or no device, 3 an exception was raised.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

[[noreturn]] void stop(const char *text) {
  std::fprintf(stderr, "pipeline_probe: %s\n", text);
  std::exit(2);
}

// Names the module and offset of the fault, then ends the process without the Windows error dialog.
LONG WINAPI report_crash(EXCEPTION_POINTERS *info) {
  char name[MAX_PATH] = "?";
  HMODULE module = nullptr;
  void *address = info->ExceptionRecord->ExceptionAddress;
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         static_cast<const char *>(address), &module)) {
    GetModuleFileNameA(module, name, MAX_PATH);
  }
  const char *slash = std::strrchr(name, '\\');
  const auto offset = reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(module);
  std::printf("crash %08lx %s+%llx", info->ExceptionRecord->ExceptionCode, slash ? slash + 1 : name,
              static_cast<unsigned long long>(offset));
  if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2) {
    std::printf(" %s %llx", info->ExceptionRecord->ExceptionInformation[0] == 0 ? "read" : "write",
                static_cast<unsigned long long>(info->ExceptionRecord->ExceptionInformation[1]));
  }
  std::printf("\n");
  std::fflush(stdout);
  TerminateProcess(GetCurrentProcess(), 3);
  return EXCEPTION_EXECUTE_HANDLER;
}

std::vector<std::uint32_t> read_spirv(const char *path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) stop("cannot read a SPIR-V file");
  const std::streamsize size = file.tellg();
  if (size <= 0 || size % 4 != 0) stop("a SPIR-V file has a bad size");
  std::vector<std::uint32_t> words(static_cast<std::size_t>(size) / 4u);
  file.seekg(0);
  file.read(reinterpret_cast<char *>(words.data()), size);
  if (!file) stop("cannot read a SPIR-V file");
  return words;
}

} // namespace

int main(int argc, char **argv) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  SetUnhandledExceptionFilter(report_crash);

  const char *vertexPath = nullptr, *fragmentPath = nullptr;
  bool useInterlock = true, optimise = true;
  std::vector<VkSpecializationMapEntry> entries;
  std::vector<std::uint32_t> values;
  for (int i = 1; i < argc; ++i) {
    const std::string argument = argv[i];
    const bool hasValue = i + 1 < argc;
    if (argument == "--vert" && hasValue) vertexPath = argv[++i];
    else if (argument == "--frag" && hasValue) fragmentPath = argv[++i];
    else if (argument == "--no-interlock") useInterlock = false;
    else if (argument == "--disable-optimization") optimise = false;
    else if (argument == "--spec" && hasValue) {
      char *end = nullptr;
      const unsigned long id = std::strtoul(argv[++i], &end, 10);
      if (*end != '=') stop("--spec wants <id>=<hex>");
      entries.push_back({static_cast<std::uint32_t>(id), static_cast<std::uint32_t>(values.size() * 4u), 4});
      values.push_back(static_cast<std::uint32_t>(std::strtoul(end + 1, nullptr, 16)));
    } else stop("unknown argument");
  }
  if (!vertexPath || !fragmentPath) stop("--vert and --frag are required");
  const std::vector<std::uint32_t> vertexWords = read_spirv(vertexPath), fragmentWords = read_spirv(fragmentPath);

  const HMODULE loader = LoadLibraryA("vulkan-1.dll");
  if (!loader) stop("no vulkan-1.dll");
  const auto getInstance = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
      reinterpret_cast<void *>(GetProcAddress(loader, "vkGetInstanceProcAddr")));
  VkInstance instance = VK_NULL_HANDLE;
#define LOAD(name) const auto name = reinterpret_cast<PFN_##name>(getInstance(instance, #name)); if (!name) stop("missing " #name)
  LOAD(vkCreateInstance);
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_2;
  VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  instanceInfo.pApplicationInfo = &app;
  if (vkCreateInstance(&instanceInfo, nullptr, &instance) != VK_SUCCESS) stop("vkCreateInstance");
  LOAD(vkEnumeratePhysicalDevices);
  LOAD(vkCreateDevice);
  LOAD(vkCreateShaderModule);
  LOAD(vkCreateDescriptorSetLayout);
  LOAD(vkCreatePipelineLayout);
  LOAD(vkCreateRenderPass);
  LOAD(vkCreateGraphicsPipelines);
#undef LOAD
  std::uint32_t count = 1;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  if (vkEnumeratePhysicalDevices(instance, &count, &physical) < 0 || count == 0) stop("no Vulkan device");

  const float priority = 1.0f;
  VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queue.queueCount = 1;
  queue.pQueuePriorities = &priority;
  VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT interlock{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
  interlock.fragmentShaderPixelInterlock = VK_TRUE;
  VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  v12.timelineSemaphore = VK_TRUE;
  if (useInterlock) v12.pNext = &interlock;
  VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  features.pNext = &v12;
  features.features.dualSrcBlend = VK_TRUE;
  features.features.fragmentStoresAndAtomics = VK_TRUE;
  features.features.independentBlend = VK_TRUE;
  features.features.largePoints = VK_TRUE;
  const char *extension = VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME;
  VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  deviceInfo.pNext = &features;
  deviceInfo.queueCreateInfoCount = 1;
  deviceInfo.pQueueCreateInfos = &queue;
  deviceInfo.enabledExtensionCount = useInterlock ? 1u : 0u;
  deviceInfo.ppEnabledExtensionNames = &extension;
  VkDevice device = VK_NULL_HANDLE;
  if (vkCreateDevice(physical, &deviceInfo, nullptr, &device) != VK_SUCCESS) stop("vkCreateDevice");

  const auto module = [&](const std::vector<std::uint32_t> &words) {
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = words.size() * 4u;
    info.pCode = words.data();
    VkShaderModule out = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &info, nullptr, &out) != VK_SUCCESS) stop("vkCreateShaderModule");
    return out;
  };
  const VkSpecializationInfo specialization{static_cast<std::uint32_t>(entries.size()), entries.data(), values.size() * 4u,
                                            values.data()};
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = module(vertexWords);
  stages[0].pName = stages[1].pName = "main";
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = module(fragmentWords);
  stages[1].pSpecializationInfo = &specialization;

  VkDescriptorSetLayoutBinding bindings[6]{};
  bindings[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  for (std::uint32_t i = 1; i < 6; ++i) {
    bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  }
  VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  setInfo.bindingCount = 6;
  setInfo.pBindings = bindings;
  VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
  if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout) != VK_SUCCESS) stop("vkCreateDescriptorSetLayout");
  const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32};
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &setLayout;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &push;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS) stop("vkCreatePipelineLayout");

  VkSubpassDescription subpass{};
  VkSubpassDependency self{0, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                           VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                           VK_DEPENDENCY_BY_REGION_BIT};
  VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  passInfo.subpassCount = 1;
  passInfo.pSubpasses = &subpass;
  passInfo.dependencyCount = 1;
  passInfo.pDependencies = &self;
  VkRenderPass renderPass = VK_NULL_HANDLE;
  if (vkCreateRenderPass(device, &passInfo, nullptr, &renderPass) != VK_SUCCESS) stop("vkCreateRenderPass");

  const VkVertexInputBindingDescription binding{0, 32, VK_VERTEX_INPUT_RATE_VERTEX};
  const VkVertexInputAttributeDescription attributes[8] = {
      {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},  {1, 0, VK_FORMAT_R8G8B8A8_UINT, 8}, {2, 0, VK_FORMAT_R32_SFLOAT, 12},
      {3, 0, VK_FORMAT_R16G16_UINT, 16},   {4, 0, VK_FORMAT_R32_UINT, 20},     {5, 0, VK_FORMAT_R16G16_UINT, 24},
      {6, 0, VK_FORMAT_R8_UNORM, 28},      {7, 0, VK_FORMAT_R16_UINT, 30}};
  VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vertexInput.vertexBindingDescriptionCount = 1;
  vertexInput.pVertexBindingDescriptions = &binding;
  vertexInput.vertexAttributeDescriptionCount = 8;
  vertexInput.pVertexAttributeDescriptions = attributes;
  VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  raster.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  const VkDynamicState dynamicStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamicStates;
  VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.flags = optimise ? 0 : VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT;
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vertexInput;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &multisample;
  info.pColorBlendState = &blend;
  info.pDynamicState = &dynamic;
  info.layout = layout;
  info.renderPass = renderPass;
  VkPipeline pipeline = VK_NULL_HANDLE;
  const auto start = std::chrono::steady_clock::now();
  const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  if (result == VK_SUCCESS) std::printf("ok %.1f\n", ms);
  else std::printf("fail %d %.1f\n", result, ms);
  std::fflush(stdout);
  // The process ends here on purpose without destroying anything: only the compile is under study.
  TerminateProcess(GetCurrentProcess(), result == VK_SUCCESS ? 0u : 1u);
  return 0;
}
