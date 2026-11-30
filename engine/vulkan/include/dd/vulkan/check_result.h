#pragma once

#include <vulkan/vulkan.h>

namespace dd_vulkan {

void checkVkResult(VkResult result, const char* operation);

} // namespace dd_vulkan
