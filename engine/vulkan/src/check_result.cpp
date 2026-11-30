#include "dd/vulkan/check_result.h"

#include <stdexcept>
#include <string>

namespace dd_vulkan {

void checkVkResult(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string(operation) + " failed with VkResult " + std::to_string(result));
    }
}

} // namespace dd_vulkan
