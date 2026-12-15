layout(set = 1, binding = 0, std140, column_major) uniform Camera {
    mat4 V;
    mat4 P;
    vec4 eye;
    mat4 inverseVP;
    vec2 jitter;       // 本帧的 NDC 亚像素偏移，VP 本身保持无抖动。
    vec2 viewportSize; // 全分辨率 GBuffer 的宽、高（像素）。
};
