// Backend factories, private to HLIB::Engine::RHI. Each is defined only when its backend is compiled in.
#pragma once
#include "HLIB/Engine/RHI/RHI.hpp"

namespace HLIB::Engine::RHI {
HLIB::Engine::Core::Result<std::unique_ptr<Device>> CreateVulkanDevice(const DeviceOptions& opt);
HLIB::Engine::Core::Result<std::unique_ptr<Device>> CreateGlesDevice(const DeviceOptions& opt);
}  // namespace HLIB::Engine::RHI
