#version 450
#extension GL_GOOGLE_include_directive : require

#include "camera.glsl"
#include "surfel.glsl"

layout(set = 0, binding = 0, std430) readonly buffer Geometry { Surfel surfels[]; };
layout(set = 0, binding = 1, std430) readonly buffer Recycle { SurfelRecycleInfo recycleInfo[]; };
layout(push_constant) uniform View { uint showSkyVisibility; };

layout(location = 0) out vec2 localPosition;
layout(location = 1) out vec3 worldPosition;
layout(location = 2) flat out float radius;
layout(location = 3) flat out vec3 color;
layout(location = 4) flat out vec2 centerPixel;

void main() {
    // 一个实例对应池中的一个固定 ID。alive 的压紧顺序每帧可能变化，按 ID 画能稳定重叠顺序。
    uint id = uint(gl_InstanceIndex);
    // 空槽移出裁剪空间。R 还要跳过本帧刚生成、尚未追踪的圆盘，V 仍可查看它们。
    if (recycleInfo[id].life == 0u || (showSkyVisibility != 0u && recycleInfo[id].frame == 0u)) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }

    // 在圆盘自身的切平面内展开两个三角形。法线接近 Z 轴时换一个参考轴。
    vec3 position = surfels[id].position;
    vec3 normal = surfels[id].normal;
    vec3 axis = abs(normal.z) < 0.99 ? vec3(0, 0, 1) : vec3(0, 1, 0);
    vec3 tangent = normalize(cross(axis, normal));
    vec3 bitangent = cross(normal, tangent);
    const vec2 corners[6] = vec2[](
        vec2(-1, -1), vec2(1, -1), vec2(1, 1),
        vec2(-1, -1), vec2(1, 1), vec2(-1, 1));
    localPosition = corners[gl_VertexIndex];
    radius = surfels[id].radius;
    worldPosition = position + radius * (localPosition.x * tangent + localPosition.y * bitangent);
    mat4 vp = P * V;
    gl_Position = vp * vec4(worldPosition, 1.0);
    gl_Position.xy += jitter * gl_Position.w;

    // 单独投影圆心，让白点始终保持相同的屏幕尺寸。
    vec4 center = vp * vec4(position, 1.0);
    centerPixel = center.w > 0.0 ? (center.xy / center.w + jitter + 1.0) * 0.5 * viewportSize : vec2(-10.0);

    // R 显示环境可见度，V 保留按槽位编号生成的稳定颜色。
    if (showSkyVisibility != 0u) {
        // 只在显示时抬高黑位，确保完全遮挡的圆盘仍能和没有圆盘的黑色空隙区分开。
        color = vec3(mix(0.02, 1.0, surfels[id].skyVisibility));
        return;
    }
    // V 视图中青色代表尚未唤醒的圆盘，转动相机后可观察它恢复为普通 ID 色。
    if ((recycleInfo[id].status & surfelSleeping) != 0u) {
        color = vec3(0.0, 1.0, 1.0);
        return;
    }
    uint hash = hash32(id);
    vec3 rgb = vec3(hash & 255u, (hash >> 8) & 255u, (hash >> 16) & 255u) / 255.0;
    color = 0.06 + 0.9 * rgb * rgb;
}
