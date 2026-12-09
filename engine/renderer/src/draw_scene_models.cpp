#include "draw_scene_models.h"

#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>

namespace dd_renderer {

void drawSceneModels(VkCommandBuffer commands, VkPipelineLayout layout, std::span<const SceneObject> objects,
                     std::uint32_t modelMatrixOffset, std::span<const Matrix4> previousMVP) {
    const Model* boundModel = nullptr;
    VkDescriptorSet boundMaterial = VK_NULL_HANDLE;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const auto& object = objects[i];
        const Model& model = *object.model;
        if (boundModel != &model) {
            const VkBuffer vertices = model.vertexBuffer();
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(commands, 0, 1, &vertices, &offset);
            vkCmdBindIndexBuffer(commands, model.indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
            boundModel = &model;
        }
        const bool mirrored = glm::determinant(glm::mat3(object.modelMatrix)) < 0.0f;
        vkCmdSetFrontFace(commands, mirrored ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
        vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_VERTEX_BIT, modelMatrixOffset,
                           sizeof(Matrix4), glm::value_ptr(object.modelMatrix));
        if (!previousMVP.empty()) {
            vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_VERTEX_BIT, sizeof(Matrix4),
                               sizeof(Matrix4), glm::value_ptr(previousMVP[i]));
        }
        for (const auto& part : model.primitives()) {
            if (model.material(part.materialIndex).alphaMode == AlphaMode::Blend) continue;
            const VkDescriptorSet materialSet = model.texture(part.materialIndex).set();
            if (materialSet != boundMaterial) {
                const bool doubleSided = model.material(part.materialIndex).doubleSided;
                vkCmdSetCullMode(commands, doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);
                vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &materialSet, 0, nullptr);
                boundMaterial = materialSet;
            }
            vkCmdDrawIndexed(commands, part.indexCount, 1, part.firstIndex, 0, 0);
        }
    }
}

} // namespace dd_renderer
