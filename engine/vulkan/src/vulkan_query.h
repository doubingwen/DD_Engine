#pragma once

#include "dd/vulkan/check_result.h"

#include <cstdint>
#include <vector>

namespace dd_vulkan {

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
