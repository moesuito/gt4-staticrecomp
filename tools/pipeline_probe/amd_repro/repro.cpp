// MIT License. Copyright (c) 2026 GT4Recomp contributors.
//
// AMD Windows Vulkan driver: access violation inside vkCreateGraphicsPipelines (amdvlk64.dll 32.0.21045.29003, RX 6600).
//
//   repro.exe [crash.frag.spv] [--no-opt] [--validate]
//
// Creates one graphics pipeline: a full-screen triangle and the fragment shader given (default crash.frag.spv, next to
// triangle.vert.spv in the current folder). No window, no swapchain, no pipeline cache, no specialization constants.
//   --no-opt    sets VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT (the crash goes away)
//   --validate  turns on VK_LAYER_KHRONOS_validation (needs the Vulkan SDK); it reports nothing
// Prints the driver, then "ok" (exit 0) or "CRASH <module>+<offset>" (exit 3).
#include <vulkan/vulkan.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

static LONG WINAPI on_crash(EXCEPTION_POINTERS *info) {
  char path[MAX_PATH] = "?";
  HMODULE module = nullptr;
  char *address = static_cast<char *>(info->ExceptionRecord->ExceptionAddress);
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, address, &module))
    GetModuleFileNameA(module, path, MAX_PATH);
  const char *name = std::strrchr(path, '\\');
  std::printf("CRASH %08lx at %s+0x%llx, access to address 0x%llx\n", info->ExceptionRecord->ExceptionCode, name ? name + 1 : path,
              static_cast<unsigned long long>(address - reinterpret_cast<char *>(module)),
              static_cast<unsigned long long>(info->ExceptionRecord->ExceptionInformation[1]));
  std::fflush(stdout);
  TerminateProcess(GetCurrentProcess(), 3);
  return EXCEPTION_EXECUTE_HANDLER;
}

static void need(bool ok, const char *what) {
  if (ok) return;
  std::fprintf(stderr, "failed: %s\n", what);
  std::exit(2);
}

static VkShaderModule load(VkDevice device, const char *path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  need(file.good(), path);
  const std::streamsize size = file.tellg();
  std::vector<std::uint32_t> words(static_cast<std::size_t>(size) / 4);
  file.seekg(0);
  file.read(reinterpret_cast<char *>(words.data()), size);
  VkShaderModuleCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  info.codeSize = words.size() * 4;
  info.pCode = words.data();
  VkShaderModule out = VK_NULL_HANDLE;
  need(vkCreateShaderModule(device, &info, nullptr, &out) == VK_SUCCESS, "vkCreateShaderModule");
  return out;
}

int main(int argc, char **argv) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  SetUnhandledExceptionFilter(on_crash);
  const char *fragment = "crash.frag.spv";
  bool optimise = true, validate = false;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--no-opt")) optimise = false;
    else if (!std::strcmp(argv[i], "--validate")) validate = true;
    else fragment = argv[i];
  }

  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.apiVersion = VK_API_VERSION_1_2;
  const char *layer = "VK_LAYER_KHRONOS_validation";
  VkInstanceCreateInfo instanceInfo{};
  instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  instanceInfo.pApplicationInfo = &app;
  instanceInfo.enabledLayerCount = validate ? 1u : 0u;
  instanceInfo.ppEnabledLayerNames = &layer;
  VkInstance instance;
  need(vkCreateInstance(&instanceInfo, nullptr, &instance) == VK_SUCCESS, "vkCreateInstance");

  // The first AMD GPU, or the first GPU when there is none.
  std::uint32_t count = 8;
  VkPhysicalDevice devices[8];
  need(vkEnumeratePhysicalDevices(instance, &count, devices) >= 0 && count > 0, "vkEnumeratePhysicalDevices");
  VkPhysicalDevice physical = devices[0];
  for (std::uint32_t i = count; i-- > 0;) {
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(devices[i], &p);
    if (p.vendorID == 0x1002) physical = devices[i];
  }
  VkPhysicalDeviceDriverProperties driver{};
  driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
  VkPhysicalDeviceProperties2 properties{};
  properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  properties.pNext = &driver;
  vkGetPhysicalDeviceProperties2(physical, &properties);
  std::printf("%s (%04x:%04x), %s %s\n", properties.properties.deviceName, properties.properties.vendorID,
              properties.properties.deviceID, driver.driverName, driver.driverInfo);

  const float priority = 1.0f;
  VkDeviceQueueCreateInfo queue{};
  queue.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  queue.queueCount = 1;
  queue.pQueuePriorities = &priority;
  VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT interlock{};
  interlock.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT;
  interlock.fragmentShaderPixelInterlock = VK_TRUE;
  VkPhysicalDeviceFeatures features{};
  features.fragmentStoresAndAtomics = VK_TRUE;
  const char *extension = VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME;
  VkDeviceCreateInfo deviceInfo{};
  deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  deviceInfo.pNext = &interlock;
  deviceInfo.queueCreateInfoCount = 1;
  deviceInfo.pQueueCreateInfos = &queue;
  deviceInfo.enabledExtensionCount = 1;
  deviceInfo.ppEnabledExtensionNames = &extension;
  deviceInfo.pEnabledFeatures = &features;
  VkDevice device;
  need(vkCreateDevice(physical, &deviceInfo, nullptr, &device) == VK_SUCCESS, "vkCreateDevice");

  // Set 0: binding 0 a dynamic uniform buffer, bindings 1 to 5 storage images. 32 bytes of push constants.
  VkDescriptorSetLayoutBinding bindings[6]{};
  for (std::uint32_t i = 0; i < 6; ++i)
    bindings[i] = {i, i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                   VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo setInfo{};
  setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  setInfo.bindingCount = 6;
  setInfo.pBindings = bindings;
  VkDescriptorSetLayout set;
  need(vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &set) == VK_SUCCESS, "vkCreateDescriptorSetLayout");
  const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32};
  VkPipelineLayoutCreateInfo layoutInfo{};
  layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &set;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &push;
  VkPipelineLayout layout;
  need(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) == VK_SUCCESS, "vkCreatePipelineLayout");

  VkSubpassDescription subpass{};
  VkRenderPassCreateInfo passInfo{};
  passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  passInfo.subpassCount = 1;
  passInfo.pSubpasses = &subpass;
  VkRenderPass pass;
  need(vkCreateRenderPass(device, &passInfo, nullptr, &pass) == VK_SUCCESS, "vkCreateRenderPass");

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].pName = stages[1].pName = "main";
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = load(device, "triangle.vert.spv");
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = load(device, fragment);
  VkPipelineVertexInputStateCreateInfo vertexInput{};
  vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo assembly{};
  assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  const VkViewport view{0, 0, 64, 64, 0, 1};
  const VkRect2D scissor{{0, 0}, {64, 64}};
  VkPipelineViewportStateCreateInfo viewport{};
  viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  viewport.viewportCount = viewport.scissorCount = 1;
  viewport.pViewports = &view;
  viewport.pScissors = &scissor;
  VkPipelineRasterizationStateCreateInfo raster{};
  raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo samples{};
  samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkGraphicsPipelineCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  info.flags = optimise ? 0 : VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT;
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vertexInput;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &samples;
  info.layout = layout;
  info.renderPass = pass;
  std::printf("vkCreateGraphicsPipelines, %s%s ...\n", fragment, optimise ? "" : ", optimisation disabled");
  std::fflush(stdout);
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
  std::printf("%s (VkResult %d)\n", result == VK_SUCCESS ? "ok" : "error", result);
  return result == VK_SUCCESS ? 0 : 1;
}
