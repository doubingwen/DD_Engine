// 多尺度均值估计，参考 W298/SurfelGI 的 MultiscaleMeanEstimator.slang。
// Copyright (c) 2024 W298，MIT 许可见 third_party/SurfelGI/LICENSE。
// 返回新的长期均值，通过 inout 把更新后的统计量写回同一个圆盘。
vec3 updateMsme(vec3 current, vec3 mean, uint history, inout MsmeHistory data) {
    // 首次追踪、复用 ID 或切换追踪内容时，不能读上一次的统计量。
    if (history == 0u) {
        data = MsmeHistory(current, 1.0, vec3(0.0), 1.0);
        return current;
    }

    const float shortBlend = 0.03;
    const vec3 luma = vec3(0.299, 0.587, 0.114);
    // 前几帧先取累计平均，样本足够后再转为指数移动平均。
    float runningWeight = 1.0 / float(history + 1u);
    vec3 highThreshold = data.shortMean + 0.1 + 8.0 * sqrt(max(data.variance, vec3(1e-5)));

    // 分别用更新前、后的短期均值计算偏差。方差用更长的时间窗口。
    vec3 delta = current - data.shortMean;
    data.shortMean = mix(data.shortMean, current, max(runningWeight, shortBlend));
    vec3 delta2 = current - data.shortMean;
    data.variance = mix(data.variance, delta * delta2, max(runningWeight, 0.5 * shortBlend));
    vec3 sigma = sqrt(max(data.variance, vec3(1e-5)));

    // 长短期均值的差距超过平常的波动并持续多帧时，加快跟随。
    float relativeDiff = dot(luma, abs(mean - data.shortMean) / sigma);
    data.inconsistency = mix(data.inconsistency, relativeDiff, 0.08);
    float change = relativeDiff * max(0.02, data.inconsistency - 0.2);
    float catchUp = smoothstep(0.0, 1.0, change) * data.vbbr;

    // 将本帧的噪声估计平滑后留给下一帧。
    float reduction = clamp(0.5 * dot(luma, data.shortMean / sigma), 1.0 / 32.0, 1.0);
    data.vbbr = mix(data.vbbr, reduction, 0.1);

    // 少量路径很难命中小灯。保留原始样本的基础贡献，只限制快速跟随时额外放大的亮点。
    float baseWeight = max(runningWeight, 1.0 / 256.0);
    float weight = max(baseWeight, catchUp);
    vec3 limited = min(current, highThreshold);
    return mix(mean, limited, weight) + (current - limited) * baseWeight;
}
