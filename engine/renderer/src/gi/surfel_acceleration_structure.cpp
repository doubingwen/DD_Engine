#include "surfel_acceleration_structure.h"
#include "surfel_compute_bindings.h"

#include "dd/renderer/scene.h"
#include "dd/renderer/scene_ray_tracing.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/upload_buffer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <glm/geometric.hpp>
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

using Geometry = SurfelAccelerationStructure::Geometry;
using EmissiveTriangle = SurfelAccelerationStructure::EmissiveTriangle;

struct EmissivePart {
    std::uint32_t partIndex;
    std::span<const Model::EmissiveTriangle> triangles;
};

Build modelTriangles(VkDevice device, const Model& model, const VkPhysicalDeviceAccelerationStructurePropertiesKHR& limits,
                     std::vector<Geometry>& geometries, std::vector<EmissivePart>& emitters) {
    Build build;
    if (!model.vertexCount()) return build;
    if (model.vertexCount() - 1 > UINT32_MAX) throw std::length_error("Too many vertices for surfel BLAS");
    const auto vertices = bufferAddress(device, model.vertexBuffer()) + offsetof(ModelVertex, position);
    const auto indices = bufferAddress(device, model.indexBuffer());
    uint64_t triangleCount = 0;
    const auto parts = model.primitives();
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto& part = parts[i];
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
        const auto lights = model.emissiveTriangles(i);
        if (!lights.empty()) emitters.push_back({static_cast<std::uint32_t>(geometries.size()), lights});
        geometries.push_back({vertices, triangles.indexData.deviceAddress, &model, part.materialIndex});
    }
    return build;
}

// 每个实例在不同位置发光。保持 A/B/C 顺序不变，方便着色器用同一组重心坐标插值 UV。
void appendEmitters(const SceneObject& object, std::span<const EmissivePart> emitters, std::span<Geometry> geometries,
                    std::vector<EmissiveTriangle>& table) {
    if (emitters.empty()) return;
    const glm::mat3 linear{object.modelMatrix};
    const auto normalMatrix = glm::transpose(glm::inverse(linear));
    const bool mirrored = glm::determinant(linear) < 0.0f;
    for (const auto& part : emitters) {
        if (part.partIndex >= 0x80000000u || part.triangles.size() > UINT32_MAX - table.size())
            throw std::length_error("Too many emissive triangles for surfel sampling");
        auto& geometry = geometries[part.partIndex];
        if (geometry.firstEmitter == UINT32_MAX) geometry.firstEmitter = static_cast<std::uint32_t>(table.size());
        const float sides = object.model->material(geometry.materialIndex).doubleSided ? 2.0f : 1.0f;
        for (std::uint32_t i = 0; i < part.triangles.size(); ++i) {
            const auto& source = part.triangles[i];
            const glm::vec3 a{object.modelMatrix * glm::vec4{source.a, 1}};
            const glm::vec3 b{object.modelMatrix * glm::vec4{source.b, 1}};
            const glm::vec3 c{object.modelMatrix * glm::vec4{source.c, 1}};
            // 取重心处的顶点法线与 traceSurface 对齐。无法线时由实例是否镜像决定是否反转绕序。
            const glm::vec3 normal = normalMatrix * source.normal;
            const float alignment = glm::dot(glm::cross(b - a, c - a), normal);
            const bool flip = glm::dot(normal, normal) > 1e-10f && alignment != 0 ? alignment < 0 : mirrored;
            const auto index = part.partIndex | (flip ? 0x80000000u : 0u);
            // areaPdf 暂存单位面积的权重。所有实例登记后再除以总权重。
            table.push_back({a, sides * source.luminance, b, index, c, i});
        }
    }
}

// 一次构建别名表。每个槽先以相同概率抽中，再由 aliasProbability 决定保留自身还是改用 aliasIndex。
void buildEmitterAliasTable(std::vector<EmissiveTriangle>& table, std::span<Geometry> geometries) {
    if (table.empty()) return;
    std::vector<double> weights;
    weights.reserve(table.size());
    double total = 0;
    for (auto& triangle : table) {
        const float area = 0.5f * glm::length(glm::cross(triangle.b - triangle.a, triangle.c - triangle.a));
        // 退化三角形保留槽位，保证 firstEmitter + primitiveIndex 可以反查。
        const double weight = static_cast<double>(area) * triangle.areaPdf;
        if (!(weight > 0) || !std::isfinite(weight)) triangle.areaPdf = 0;
        weights.push_back(triangle.areaPdf > 0 ? weight : 0);
        total += weights.back();
    }
    if (total == 0) {
        table.clear();
        for (auto& geometry : geometries) geometry.firstEmitter = UINT32_MAX;
        return;
    }
    std::vector<std::uint32_t> small, large;
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        auto& triangle = table[i];
        // 选面概率为面积 × 亮度 × 面数 / 总权重。面内均匀采样抵消了面积项。
        triangle.areaPdf = static_cast<float>(triangle.areaPdf / total);
        triangle.aliasProbability = 1;
        triangle.aliasIndex = i;
        weights[i] *= static_cast<double>(table.size()) / total;
        (weights[i] < 1 ? small : large).push_back(i);
    }
    while (!small.empty() && !large.empty()) {
        const auto low = small.back();
        const auto high = large.back();
        small.pop_back();
        large.pop_back();
        table[low].aliasProbability = static_cast<float>(weights[low]);
        table[low].aliasIndex = high;
        weights[high] -= 1 - weights[low];
        (weights[high] < 1 ? small : large).push_back(high);
    }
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
    VkPhysicalDevice physicalDevice, const Scene& scene) {
    const BuildContext context{device.handle(), physicalDevice};
    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 properties{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &limits};
    vkGetPhysicalDeviceProperties2(physicalDevice, &properties);

    // 同一个 Model 可以有多个实例。BLAS 只读模型空间的顶点和索引，变换留给 TLAS。
    struct ModelBlas {
        VkDeviceAddress address{};
        uint32_t firstGeometry{};
        std::vector<EmissivePart> emitters;
    };
    std::unordered_map<const Model*, ModelBlas> addresses;
    std::vector<Build> builds;
    std::vector<VkAccelerationStructureInstanceKHR> instances;
    VkDeviceSize scratchSize = 0;
    for (const auto& object : scene.objects()) {
        // Vulkan 要求实例变换的线性部分可逆。略过缩放到零的模型。
        if (glm::determinant(glm::mat3(object.modelMatrix)) == 0.0f) continue;
        auto [entry, firstUse] = addresses.try_emplace(object.model.get());
        auto& modelBlas = entry->second;
        if (firstUse) {
            if (geometries_.size() > 0xffffffu) throw std::length_error("Surfel geometry offset exceeds 24 bits");
            modelBlas.firstGeometry = static_cast<uint32_t>(geometries_.size());
            Build triangles = modelTriangles(context.device, *object.model, limits, geometries_, modelBlas.emitters);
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
        appendEmitters(object, modelBlas.emitters, geometries_, emissiveTriangles_);
    }
    if (instances.empty()) return;
    buildEmitterAliasTable(emissiveTriangles_, geometries_);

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
        // Surfel 反弹和主画面局部光阴影共享同一份 TLAS。
        surfelBarrier(commands, stage, write,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, read);
    };
    device.submitUploadAndWait(recordBuilds);
}

SurfelAccelerationStructure::~SurfelAccelerationStructure() = default;

VkAccelerationStructureKHR SurfelAccelerationStructure::handle() const noexcept {
    return topLevel_ ? topLevel_->handle : VK_NULL_HANDLE;
}

SceneRayTracing::SceneRayTracing(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                               const Scene& scene)
    : device_(device), physicalDevice_(physicalDevice), scene_(scene) {}

SceneRayTracing::~SceneRayTracing() = default;

const SurfelAccelerationStructure& SceneRayTracing::acceleration() {
    // 局部光和 GI 可以在同一帧分别请求，版本一致时无需重复遍历场景。
    if (acceleration_ && revision_ == scene_.geometryRevision()) return *acceleration_;
    if (acceleration_) {
        dd_vulkan::checkVkResult(vkDeviceWaitIdle(device_.handle()), "vkDeviceWaitIdle(rebuild scene)");
        acceleration_.reset();
    }
    acceleration_ = std::make_unique<SurfelAccelerationStructure>(device_, physicalDevice_, scene_);
    revision_ = scene_.geometryRevision();
    return *acceleration_;
}

VkAccelerationStructureKHR SceneRayTracing::tlas() {
    return device_.supportsRayQuery() ? acceleration().handle() : VK_NULL_HANDLE;
}

} // namespace dd_renderer
