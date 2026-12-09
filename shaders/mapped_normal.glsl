vec3 mappedNormal(vec3 N, vec4 worldTangent, vec3 tangentNormal,
                  vec3 dpdx, vec3 dpdy, vec2 duvdx, vec2 duvdy) {
    vec3 T = worldTangent.xyz;
    float handedness = worldTangent.w;
    if (handedness == 0.0) {
        // 未提供切线的网格从同一三角形的位置和 UV 导数重建。
        float det = duvdx.x * duvdy.y - duvdx.y * duvdy.x;
        if (abs(det) < 1e-12) return N;
        T = (dpdx * duvdy.y - dpdy * duvdx.y) / det;
        vec3 B = (dpdy * duvdx.x - dpdx * duvdy.x) / det;
        handedness = sign(dot(cross(N, T), B));
    }
    T -= N * dot(N, T);
    if (dot(T, T) < 1e-12) return N;
    T = normalize(T);
    return normalize(mat3(T, handedness * cross(N, T), N) * tangentNormal);
}
