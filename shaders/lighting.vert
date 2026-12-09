#version 450

// 三个顶点的 NDC 坐标覆盖整个视口，无需模型顶点缓冲。
void main() {
    const vec2 corners[3] = vec2[](vec2(-1, -1), vec2(3, -1), vec2(-1, 3));
    gl_Position = vec4(corners[gl_VertexIndex], 0, 1);
}
