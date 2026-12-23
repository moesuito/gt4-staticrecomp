// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-218: the menu drawn by the graphics card, without a window, against the same shapes painted on the processor
// (native/overlay_shapes_painter.hpp). `--over <picture.ppm> <output.ppm>` draws it over a picture of the game, where the blur shows.
// Exit 77: no usable Vulkan device.
#include "hw_shape_layer.hpp"

#pragma clang diagnostic ignored "-Wmissing-field-initializers"

#include "../../overlay_menu_rows.hpp"
#include "../../overlay_menu_scene.hpp"
#include "../../overlay_shapes_painter.hpp"
#include "../writeback/hw_gs_vulkan_device_table.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {
using gt4::overlay::Canvas;

int failures = 0;
void check(bool good, const std::string &what) {
  std::printf("%s  %s\n", good ? "PASS" : "FAIL", what.c_str());
  if (!good) ++failures;
}

struct Card {
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  std::uint32_t family = 0;

  bool open(std::string &error) {
    if (!gt4::hw::vulkan_loader::load_loader(error)) return false;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS) return error = "no instance", false;
    std::vector<std::string> missing;
    if (!gt4::hw::vulkan_loader::load_headless_entry_points(instance, missing)) return error = "entry points missing", false;
    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());
    for (const VkPhysicalDevice candidate : devices) {
      VkPhysicalDeviceProperties properties{};
      vkGetPhysicalDeviceProperties(candidate, &properties);
      if (properties.apiVersion < VK_API_VERSION_1_2) continue;
      std::uint32_t families = 0;
      vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, nullptr);
      std::vector<VkQueueFamilyProperties> queues(families);
      vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, queues.data());
      for (std::uint32_t index = 0; index < families; ++index) {
        if ((queues[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) continue;
        physical = candidate;
        family = index;
        std::printf("card: %s\n", properties.deviceName);
        break;
      }
      if (physical != VK_NULL_HANDLE) break;
    }
    if (physical == VK_NULL_HANDLE) return error = "no Vulkan 1.2 card", false;
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queues{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queues.queueFamilyIndex = family;
    queues.queueCount = 1;
    queues.pQueuePriorities = &priority;
    VkDeviceCreateInfo made{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    made.queueCreateInfoCount = 1;
    made.pQueueCreateInfos = &queues;
    if (vkCreateDevice(physical, &made, nullptr, &device) != VK_SUCCESS) return error = "no device", false;
    if (!gt4::hw::vulkan_device::load_device_entry_points(instance, missing)) return error = "device entry points missing", false;
    vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandPoolCreateInfo pools{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pools.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pools.queueFamilyIndex = family;
    vkCreateCommandPool(device, &pools, nullptr, &pool);
    VkCommandBufferAllocateInfo buffers{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    buffers.commandPool = pool;
    buffers.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    buffers.commandBufferCount = 1;
    vkAllocateCommandBuffers(device, &buffers, &cmd);
    VkFenceCreateInfo fences{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    return vkCreateFence(device, &fences, nullptr, &fence) == VK_SUCCESS;
  }
  std::uint32_t memory(std::uint32_t bits, VkMemoryPropertyFlags wanted) const {
    VkPhysicalDeviceMemoryProperties properties{};
    gt4_hwd_vkGetPhysicalDeviceMemoryProperties(physical, &properties);
    for (std::uint32_t index = 0; index < properties.memoryTypeCount; ++index)
      if ((bits & (1u << index)) && (properties.memoryTypes[index].propertyFlags & wanted) == wanted) return index;
    return 0;
  }
};

// The picture of the game, the target it goes to, and one buffer to send the first and fetch the second.
struct Screen {
  Card &card;
  std::uint32_t width, height;
  VkImage picture = VK_NULL_HANDLE, target = VK_NULL_HANDLE;
  VkBuffer buffer = VK_NULL_HANDLE;
  std::vector<VkDeviceMemory> memories;
  std::uint8_t *mapped = nullptr;

  Screen(Card &owner, int w, int h) : card(owner), width(static_cast<std::uint32_t>(w)), height(static_cast<std::uint32_t>(h)) {
    for (VkImage *image : {&picture, &target}) {
      VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
      info.imageType = VK_IMAGE_TYPE_2D;
      info.format = VK_FORMAT_R8G8B8A8_UNORM;
      info.extent = {width, height, 1};
      info.mipLevels = info.arrayLayers = 1;
      info.samples = VK_SAMPLE_COUNT_1_BIT;
      info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
      vkCreateImage(card.device, &info, nullptr, image);
      VkMemoryRequirements needs{};
      vkGetImageMemoryRequirements(card.device, *image, &needs);
      vkBindImageMemory(card.device, *image, allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0);
    }
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = static_cast<VkDeviceSize>(width) * height * 4;
    info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    vkCreateBuffer(card.device, &info, nullptr, &buffer);
    VkMemoryRequirements needs{};
    vkGetBufferMemoryRequirements(card.device, buffer, &needs);
    const VkDeviceMemory memory = allocate(needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    vkBindBufferMemory(card.device, buffer, memory, 0);
    void *bytes = nullptr;
    vkMapMemory(card.device, memory, 0, VK_WHOLE_SIZE, 0, &bytes);
    mapped = static_cast<std::uint8_t *>(bytes);
  }
  ~Screen() {
    vkDestroyImage(card.device, picture, nullptr);
    vkDestroyImage(card.device, target, nullptr);
    vkDestroyBuffer(card.device, buffer, nullptr);
    for (const VkDeviceMemory memory : memories) vkFreeMemory(card.device, memory, nullptr);
  }
  VkDeviceMemory allocate(const VkMemoryRequirements &needs, VkMemoryPropertyFlags wanted) {
    VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    info.allocationSize = needs.size;
    info.memoryTypeIndex = card.memory(needs.memoryTypeBits, wanted);
    VkDeviceMemory memory = VK_NULL_HANDLE;
    vkAllocateMemory(card.device, &info, nullptr, &memory);
    memories.push_back(memory);
    return memory;
  }
  void move(VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier info{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    info.oldLayout = from;
    info.newLayout = to;
    info.srcQueueFamilyIndex = info.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    info.image = image;
    info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    info.srcAccessMask = info.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(card.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &info);
  }

  // `canvas` is the game's picture and comes back as the screen with the menu on it.
  bool draw(gt4::hw::hud::ShapeLayer &layer, std::uint32_t slot, const gt4::overlay::Surface::Frame &frame, Canvas &canvas) {
    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
      for (std::size_t channel = 0; channel < 3; ++channel) mapped[pixel * 4 + channel] = static_cast<std::uint8_t>(std::lround(canvas.rgb[pixel * 3 + channel] * 255));
      mapped[pixel * 4 + 3] = 255;
    }
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkResetCommandBuffer(card.cmd, 0);
    vkBeginCommandBuffer(card.cmd, &begin);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {width, height, 1};
    for (const VkImage image : {picture, target}) {
      move(image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      gt4_hwd_vkCmdCopyBufferToImage(card.cmd, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    }
    move(picture, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const bool drawn = layer.record(card.cmd, slot, target, frame, {picture, 0, width, height, 0, 0, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)});
    move(target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vkCmdCopyImageToBuffer(card.cmd, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
    vkEndCommandBuffer(card.cmd);
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &card.cmd;
    vkResetFences(card.device, 1, &card.fence);
    if (vkQueueSubmit(card.queue, 1, &submit, card.fence) != VK_SUCCESS) return false;
    if (vkWaitForFences(card.device, 1, &card.fence, VK_TRUE, 10'000'000'000ull) != VK_SUCCESS) return false;
    for (std::size_t pixel = 0; pixel < pixels; ++pixel)
      for (std::size_t channel = 0; channel < 3; ++channel) canvas.rgb[pixel * 3 + channel] = static_cast<float>(mapped[pixel * 4 + channel]) / 255.0f;
    return drawn;
  }
};

Canvas flat(int width, int height) {
  Canvas canvas{width, height, std::vector<float>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3)};
  for (std::size_t at = 0; at < canvas.rgb.size(); ++at) canvas.rgb[at] = at % 3 == 0 ? 0.4f : at % 3 == 1 ? 0.6f : 0.2f;
  return canvas;
}

// The largest difference and the share of values more than two steps of 255 apart.
void compare(const Canvas &card, const Canvas &reference, const std::string &name) {
  float largest = 0;
  std::size_t apart = 0, worst = 0;
  for (std::size_t at = 0; at < card.rgb.size(); ++at) {
    const float difference = std::fabs(card.rgb[at] - reference.rgb[at]) * 255;
    if (difference > largest) {
      largest = difference;
      worst = at / 3;
    }
    if (difference > 2.01f) ++apart;
  }
  const double share = static_cast<double>(apart) / static_cast<double>(card.rgb.size());
  char text[200];
  std::snprintf(text, sizeof text, "%s: the card draws what the rules say (largest difference %.1f of 255 at %zu, %zu; %.4f%% above 2)", name.c_str(),
                static_cast<double>(largest), worst % static_cast<std::size_t>(card.width), worst / static_cast<std::size_t>(card.width), share * 100);
  check(largest < 24 && share < 0.0005, text);
}

gt4::overlay_menu::GameControls controls(gt4::overlay_menu::Language language) {
  gt4::overlay_menu::GameControls all;
  all.resume = all.quit = [] {};
  all.remember = [](const std::string &, const std::string &) {};
  all.fullscreen = [] { return true; };
  all.set_fullscreen = [](bool) {};
  all.force_strength = [] { return 1.2; };
  all.set_force_strength = [](double) {};
  all.language = [language] { return language; };
  all.set_language = [](gt4::overlay_menu::Language) {};
  all.analog = gt4::controls::default_controls();
  all.set_analog = [](const std::string &, const std::string &) {};
  all.graphics = gt4::live::Graphics{};
  all.set_graphics = [](const gt4::live::Graphics &) {};
  all.has_textures = true;
  all.frame_rate = 60;
  all.set_frame_rate = [](int) {};
  return all;
}

void write_ppm(const std::filesystem::path &path, const Canvas &canvas) {
  std::FILE *file = std::fopen(path.string().c_str(), "wb");
  if (file == nullptr) return;
  std::fprintf(file, "P6\n%d %d\n255\n", canvas.width, canvas.height);
  std::vector<std::uint8_t> bytes(canvas.rgb.size());
  for (std::size_t at = 0; at < bytes.size(); ++at) bytes[at] = static_cast<std::uint8_t>(std::lround(canvas.rgb[at] * 255));
  std::fwrite(bytes.data(), 1, bytes.size(), file);
  std::fclose(file);
}

// A P6 picture of the game, to see the menu over it.
Canvas read_ppm(const std::filesystem::path &path) {
  Canvas canvas{0, 0, {}};
  std::FILE *file = std::fopen(path.string().c_str(), "rb");
  if (file == nullptr) return canvas;
  if (std::fscanf(file, "P6 %d %d 255", &canvas.width, &canvas.height) == 2 && canvas.width > 0 && canvas.height > 0) {
    std::fgetc(file);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(canvas.width) * static_cast<std::size_t>(canvas.height) * 3);
    if (std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size())
      for (const std::uint8_t byte : bytes) canvas.rgb.push_back(static_cast<float>(byte) / 255.0f);
  }
  std::fclose(file);
  return canvas;
}

}  // namespace

int main(int argc, char **argv) {
  using namespace gt4::overlay_menu;
  Card card;
  std::string error;
  if (!card.open(error)) {
    std::printf("skipped: %s\n", error.c_str());
    return 77;
  }
  {
    gt4::hw::hud::ShapeLayer layer(card.physical, card.device, 3);
    // Two sizes: the layer changes with the window.
    std::uint32_t slot = 0;
    for (const auto &[width, height] : {std::pair{1280, 720}, std::pair{854, 480}}) {
      check(layer.prepare(VK_FORMAT_R8G8B8A8_UNORM, {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)}), "the layer is ready");
      Screen screen(card, width, height);
      Menu menu(game_rows(controls(Language::pt_br)), Language::pt_br, game_pages());
      Scene scene;
      menu.open();
      scene.open();
      std::vector<std::string> steps;  // every row of every page, the question of the first page's last row, and the progress
      std::vector<View> views;
      for (std::size_t page = 0; page < game_pages().size(); ++page) {
        const std::size_t rows = menu.view().items.size();
        for (std::size_t row = 0; row < rows; ++row) {
          views.push_back(menu.view());
          steps.push_back(menu.view().items[row].id);
          if (page == 0 && row + 1 == rows) {
            menu.press(Key::accept);
            views.push_back(menu.view());
            steps.push_back("question");
            menu.press(Key::back);
          }
          menu.press(Key::down);
        }
        menu.press(Key::next_page);
      }
      views.push_back(menu.busy_view(97, 245));
      steps.push_back("progress");
      for (std::size_t step = 0; step < steps.size(); ++step) {
        for (int frame = 0; frame < 50; ++frame) scene.draw(views[step], Buttons::playstation, width, height, 1.0f / 60.0f);
        gt4::overlay::Surface surface;
        surface.show(scene.shapes(), scene.atlas());
        gt4::overlay::Surface::Frame frame;
        surface.update(frame);
        Canvas drawn = flat(width, height), reference = drawn;
        if (!screen.draw(layer, slot++ % 3, frame, drawn)) check(false, "recorded and submitted");
        gt4::overlay::paint(reference, scene.shapes(), scene.atlas());
        compare(drawn, reference, std::to_string(width) + " " + steps[step]);
      }
      layer.targets_gone();
    }
    // --over <game picture> <output>: the menu over a real picture of the game.
    if (argc == 4 && std::string(argv[1]) == "--over") {
      Canvas canvas = read_ppm(argv[2]);
      if (canvas.rgb.empty()) return 1;
      layer.prepare(VK_FORMAT_R8G8B8A8_UNORM, {static_cast<std::uint32_t>(canvas.width), static_cast<std::uint32_t>(canvas.height)});
      Screen screen(card, canvas.width, canvas.height);
      Menu menu(game_rows(controls(Language::pt_br)), Language::pt_br, game_pages());
      Scene scene;
      menu.open();
      scene.open();
      menu.press(Key::down);
      menu.press(Key::accept);
      for (int frame = 0; frame < 75; ++frame) scene.draw(menu.view(), Buttons::xbox, canvas.width, canvas.height, 1.0f / 60.0f);
      gt4::overlay::Surface surface;
      surface.show(scene.shapes(), scene.atlas());
      gt4::overlay::Surface::Frame frame;
      surface.update(frame);
      screen.draw(layer, 0, frame, canvas);
      write_ppm(argv[3], canvas);
      layer.targets_gone();
    }
  }
  std::printf("menu shapes on the card: %d failures\n", failures);
  return failures == 0 ? 0 : 1;
}
