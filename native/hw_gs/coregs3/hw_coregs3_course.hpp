// MIT License. Copyright (c) 2026 João Alano and GT4Recomp contributors.
// TASK-090 CoreGS 3.0, course cutover step 2: runs shaders/coregs3_course.comp on one graphics card, without a window, and
// reads the result back. For the test and for the offline tool; nothing in the game uses it yet (docs/COREGS3-COURSE-CUTOVER.md
// section 8). Written from the Vulkan specification, clean room (decision 0070).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "coregs3_course_batch.hpp"
#include "coregs3_course_item.hpp"

namespace gt4::hw::coregs3 {

// The two builds of the shader: additions and multiplications on the float unit, or everything in integer code.
enum class CourseShader : std::uint8_t { float_unit, integer };
const char *course_shader_name(CourseShader shader) noexcept;

struct CourseTiming {
  std::vector<double> dispatch_ms;  // one per repetition, from timestamps around the dispatch
  std::uint64_t input_bytes = 0, output_bytes = 0;
};

class CourseGpu {
public:
  CourseGpu();
  ~CourseGpu();
  CourseGpu(const CourseGpu &) = delete;
  CourseGpu &operator=(const CourseGpu &) = delete;

  // Names of the Vulkan 1.2 devices with a compute queue, in the driver's order. Empty with a reason without Vulkan.
  static std::vector<std::string> Devices(std::string &error);

  bool Create(std::size_t device, std::string &error);
  const std::string &DeviceName() const;
  // The device declares round-to-nearest and kept infinities for 32-bit floats, which `float_unit` needs to be exact.
  bool FloatUnitExact() const;
  // One line about VkPhysicalDeviceFloatControlsProperties.
  std::string FloatControls() const;

  // Runs the whole batch, `repeat` times when it is timed, and reads the last output back.
  bool Run(const gt4::coregs3::course::GpuCourseBatch &batch, CourseShader shader, gt4::coregs3::course::GpuCourseOutput &output,
           std::string &error, std::uint32_t repeat = 1, CourseTiming *timing = nullptr);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Runs items on the CPU reference and on the graphics card and counts what is equal. Items are sent a few thousand at a time.
class CourseCheck {
public:
  CourseCheck(CourseGpu &gpu, CourseShader shader) : gpu_(gpu), shader_(shader) {}
  bool Add(const gt4::coregs3::course::CourseConstants &constants, const gt4::coregs3::course::CourseStub &stub,
           std::span<const gt4::coregs3::course::CourseVertexInput> vertices, std::span<const std::uint32_t> strips,
           std::uint32_t xy_offset, std::string &error);
  // An item as the game sends it, lighting included.
  bool Add(const gt4::coregs3::course::CourseItemRead &item, std::string &error);
  bool Finish(std::string &error);

  gt4::coregs3::course::GpuCourseFields fields;
  std::string first_difference;

private:
  CourseGpu &gpu_;
  CourseShader shader_;
  gt4::coregs3::course::GpuCourseBatch batch_;
  gt4::coregs3::course::GpuCourseOutput output_;
  std::vector<gt4::coregs3::course::CourseResult> expected_;
};

}  // namespace gt4::hw::coregs3
