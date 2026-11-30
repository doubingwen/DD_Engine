#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace dd_vulkan {

inline void checkVkResult(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string(operation) + " failed with VkResult " + std::to_string(result));
    }
}

template <typename T, typename Query>
std::vector<T> queryVkList(Query query, const char* operation) {
    std::vector<T> items;
    VkResult result;
    do {
        std::uint32_t count = 0;
        checkVkResult(query(&count, nullptr), operation);
        if (count == 0) {
            return {};
        }

        items.resize(count);
        result = query(&count, items.data());
        if (result != VK_INCOMPLETE) {
            checkVkResult(result, operation);
        }
        items.resize(count);
    } while (result == VK_INCOMPLETE);
    return items;
}

} // namespace dd_vulkan
