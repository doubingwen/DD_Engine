#include "surfel_acceleration_structure.h"
#include "surfel_compute_bindings.h"

#include "dd/renderer/scene.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/upload_buffer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <glm/matrix.hpp>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace dd_renderer {
namespace {

template <typename Command>
Command loadCommand(VkDevice device, const char* name) {
    const auto command = reinterpret_cast<Command>(vkGetDeviceProcAddr(device, name));
    if (!command) throw std::runtime_error(std::string("Missing Vulkan command: ") + name);
    return command;
}

struct BuildContext {
    VkDevice device;
    VkPhysicalDevice physicalDevice;
    PFN_vkGetAccelerationStructureBuildSizesKHR sizes =
        loadCommand<PFN_vkGetAccelerationStructureBuildSizesKHR>(device, "vkGetAccelerationStructureBuildSizesKHR");
    PFN_vkCreateAccelerationStructureKHR create =
        loadCommand<PFN_vkCreateAccelerationStructureKHR>(device, "vkCreateAccelerationStructureKHR");
    PFN_vkDestroyAccelerationStructureKHR destroy =
        loadCommand<PFN_vkDestroyAccelerationStructureKHR>(device, "vkDestroyAccelerationStructureKHR");
    PFN_vkGetAccelerationStructureDeviceAddressKHR address =
        loadCommand<PFN_vkGetAccelerationStructureDeviceAddressKHR>(device, "vkGetAccelerationStructureDeviceAddressKHR");
    PFN_vkCmdBuildAccelerationStructuresKHR build =
        loadCommand<PFN_vkCmdBuildAccelerationStructuresKHR>(device, "vkCmdBuildAccelerationStructuresKHR");
};

VkDeviceAddress bufferAddress(VkDevice device, VkBuffer buffer) {
    const VkBufferDeviceAddressInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = buffer};
    return vkGetBufferDeviceAddress(device, &info);
}

VkDeviceAddress alignAddress(VkDeviceAddress address, VkDeviceSize alignment) {
    return (address + alignment - 1) & ~(alignment - 1);
}

/// 一个任务描述一份 BLAS 或 TLAS。每项几何对应一个构建范围。
struct Build {
    std::vector<VkAccelerationStructureGeometryKHR> geometries;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
    VkAccelerationStructureBuildGeometryInfoKHR info{};

    VkAccelerationStructureBuildSizesInfoKHR measure(const BuildContext& context, VkAccelerationStructureTypeKHR type) {
        info = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
            .type = type, .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
            .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
            .geometryCount = static_cast<uint32_t>(geometries.size()), .pGeometries = geometries.data()};
        std::vector<uint32_t> counts;
        for (const auto& range : ranges) counts.push_back(range.primitiveCount);
        VkAccelerationStructureBuildSizesInfoKHR sizes{.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        context.sizes(context.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, counts.data(), &sizes);
        return sizes;
    }
};

Build modelTriangles(VkDevice device, const Model& model, const VkPhysicalDeviceAccelerationStructurePropertiesKHR& limits,
                     std::vector<SurfelAccelerationStructure::Geometry>& geometries) {
    Build build;
    if (!model.vertexCount()) return build;
    if (model.vertexCount() - 1 > UINT32_MAX) throw std::length_error("Too many vertices for surfel BLAS");
    const auto vertices = bufferAddress(device, model.vertexBuffer()) + offsetof(ModelVertex, position);
    const auto indices = bufferAddress(device, model.indexBuffer());
    uint64_t triangleCount = 0;
    for (const auto& part : model.primitives()) {
        const auto alpha = model.material(part.materialIndex).alphaMode;
        if (part.indexCount < 3 || alpha == AlphaMode::Blend) continue;
        triangleCount += part.indexCount / 3;
        if (triangleCount > limits.maxPrimitiveCount || build.geometries.size() >= limits.maxGeometryCount)
            throw std::length_error("Model exceeds surfel BLAS limits");

        const VkAccelerationStructureGeometryTrianglesDataKHR triangles{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
            .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT, .vertexData = {.deviceAddress = vertices},
            .vertexStride = sizeof(ModelVertex), .maxVertex = static_cast<uint32_t>(model.vertexCount() - 1),
            .indexType = VK_INDEX_TYPE_UINT32,
            .indexData = {.deviceAddress = indices + VkDeviceSize(part.firstIndex) * sizeof(uint32_t)}};
        // 仅 MASK 需要让着色器检查候选交点。天空可见度路径仍可用 Opaque 射线标志。
        const VkGeometryFlagsKHR flags = alpha == AlphaMode::Mask ? 0u : VK_GEOMETRY_OPAQUE_BIT_KHR;
        build.geometries.push_back({.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
            .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR, .geometry = {.triangles = triangles},
            .flags = flags});
        build.ranges.push_back({.primitiveCount = part.indexCount / 3});
        // 跳过 BLEND 后，射线返回的 geometryIndex 只对应实际放入 BLAS 的部件。
        geometries.push_back({vertices, triangles.indexData.deviceAddress, &model, part.materialIndex});
    }
    return build;
}

} // namespace

/// 在底层显存被释放前销毁对应的 Vulkan 加速结构。
struct SurfelAccelerationStructure::Structure {
    VkDevice device;
    PFN_vkDestroyAccelerationStructureKHR destroy;
    dd_vulkan::DeviceLocalBuffer storage;
    VkAccelerationStructureKHR handle{};

    Structure(const BuildContext& context, Build& build, VkDeviceSize size)
        : device(context.device), destroy(context.destroy), storage(device, context.physicalDevice, size,
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) {
        const VkAccelerationStructureCreateInfoKHR info{.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
            .buffer = storage.handle(), .size = size, .type = build.info.type};
        dd_vulkan::checkVkResult(context.create(device, &info, nullptr, &handle), "vkCreateAccelerationStructureKHR");
        build.info.dstAccelerationStructure = handle;
    }
    ~Structure() { destroy(device, handle, nullptr); }
};

SurfelAccelerationStructure::SurfelAccelerationStructure(const dd_vulkan::Device& device,
    VkPhysicalDevice physicalDevice, const Scene& scene) : objects_(scene.objects().begin(), scene.objects().end()) {
    const BuildContext context{device.handle(), physicalDevice};
    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 properties{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &limits};
    vkGetPhysicalDeviceProperties2(physicalDevice, &properties);

    // 同一个 Model 可以有多个实例。BLAS 只读模型空间的顶点和索引，变换留给 TLAS。
    struct ModelBlas {
        VkDeviceAddress address{};
        uint32_t firstGeometry{};
    };
    std::unordered_map<const Model*, ModelBlas> addresses;
    std::vector<Build> builds;
    std::vector<VkAccelerationStructureInstanceKHR> instances;
    VkDeviceSize scratchSize = 0;
    for (const auto& object : objects_) {
        // Vulkan 要求实例变换的线性部分可逆。略过缩放到零的模型。
        if (glm::determinant(glm::mat3(object.modelMatrix)) == 0.0f) continue;
        auto [entry, firstUse] = addresses.try_emplace(object.model.get());
        auto& modelBlas = entry->second;
        if (firstUse) {
            if (geometries_.size() > 0xffffffu) throw std::length_error("Surfel geometry offset exceeds 24 bits");
            modelBlas.firstGeometry = static_cast<uint32_t>(geometries_.size());
            Build triangles = modelTriangles(context.device, *object.model, limits, geometries_);
            if (triangles.geometries.empty()) continue;
            auto& build = builds.emplace_back(std::move(triangles));
            const auto sizes = build.measure(context, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR);
            scratchSize = std::max(scratchSize, sizes.buildScratchSize);
            auto& blas = bottomLevels_.emplace_back(std::make_unique<Structure>(context, build, sizes.accelerationStructureSize));
            const VkAccelerationStructureDeviceAddressInfoKHR addressInfo{
                .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, .accelerationStructure = blas->handle};
            modelBlas.address = context.address(context.device, &addressInfo);
        }
        if (!modelBlas.address) continue;
        if (instances.size() >= limits.maxInstanceCount || instances.size() >= UINT32_MAX)
            throw std::length_error("Too many instances for surfel TLAS");
        VkAccelerationStructureInstanceKHR instance{};
        // Vulkan 需要按行排列的 3×4 仿射矩阵。GLM 用 [列][行] 访问。
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 4; ++col)
                instance.transform.matrix[row][col] = object.modelMatrix[col][row];
        instance.instanceCustomIndex = modelBlas.firstGeometry;
        instance.mask = 0xff;
        instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        instance.accelerationStructureReference = modelBlas.address;
        instances.push_back(instance);
    }
    if (instances.empty()) return;

    const auto bytes = std::as_bytes(std::span{instances});
    dd_vulkan::UploadBuffer staging(context.device, physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, bytes);
    dd_vulkan::DeviceLocalBuffer input(context.device, physicalDevice, bytes.size() + 15,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR);
    const auto base = bufferAddress(context.device, input.handle());
    const auto instanceAddress = alignAddress(base, 16);
    auto& top = builds.emplace_back();
    top.geometries.push_back({.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
        .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR, .geometry = {.instances = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
            .data = {.deviceAddress = instanceAddress}}}});
    top.ranges.push_back({.primitiveCount = static_cast<uint32_t>(instances.size())});
    const auto sizes = top.measure(context, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);
    topLevel_ = std::make_unique<Structure>(context, top, sizes.accelerationStructureSize);

    // 所有构建按顺序复用同一块临时显存，地址需满足设备要求的对齐值。
    const auto alignment = limits.minAccelerationStructureScratchOffsetAlignment;
    scratchSize = std::max(scratchSize, sizes.buildScratchSize);
    dd_vulkan::DeviceLocalBuffer scratch(context.device, physicalDevice, scratchSize + alignment,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    const auto scratchAddress = alignAddress(bufferAddress(context.device, scratch.handle()), alignment);
    const auto recordBuilds = [&](VkCommandBuffer commands) {
        constexpr auto stage = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        constexpr auto read = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        constexpr auto write = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        const VkBufferCopy copy{.dstOffset = instanceAddress - base, .size = bytes.size()};
        vkCmdCopyBuffer(commands, staging.handle(), input.handle(), 1, &copy);
        surfelBarrier(commands, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, stage, VK_ACCESS_2_SHADER_READ_BIT);
        for (auto& build : builds) {
            build.info.pGeometries = build.geometries.data();
            build.info.scratchData.deviceAddress = scratchAddress;
            const auto* ranges = build.ranges.data();
            context.build(commands, 1, &build.info, &ranges);
            // 下一次构建可以复用 scratch，最后一次构建 TLAS 时也能读取所有 BLAS。
            if (build.info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR)
                surfelBarrier(commands, stage, write, stage, read | write);
        }
        surfelBarrier(commands, stage, write, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, read);
    };
    device.submitUploadAndWait(recordBuilds);
}

SurfelAccelerationStructure::~SurfelAccelerationStructure() = default;

VkAccelerationStructureKHR SurfelAccelerationStructure::handle() const noexcept {
    return topLevel_ ? topLevel_->handle : VK_NULL_HANDLE;
}

bool SurfelAccelerationStructure::matches(const Scene& scene) const noexcept {
    const auto current = scene.objects();
    if (current.size() != objects_.size()) return false;
    for (std::size_t i = 0; i < current.size(); ++i) {
        if (current[i].model != objects_[i].model || current[i].modelMatrix != objects_[i].modelMatrix) return false;
    }
    return true;
}

} // namespace dd_renderer
