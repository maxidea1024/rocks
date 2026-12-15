// 내장 Perlin 3D LUT의 각 방향을 고정 축에 투영해 격자 값을 얻는다. 마지막 한 칸은
// 이음매용 복제다. 8개 격자점의 보간은 텍스처 유닛이 한 번에 처리한다.
float3 SkyCloudField(float3 p) {
    const float3 cell = frac(p / 15.0) * 15.0;
    const float3 f = frac(cell);
    const float3 uvw = (cell + f * (1.0 - f) * (2.0 * f - 1.0) + 0.5) / 16.0;
    const float3 field = cloudNoise.SampleLevel(cloudNoiseSampler, uvw, 0.0).rgb;
    return field - 127.0 / 255.0;
}

float SkyCloudNoise(float3 p) {
    return 0.5 + dot(SkyCloudField(p), float3(0.56, 0.36, 0.20));
}

// 직교 회전으로 세부 밀도 격자와 적분 평면의 축이 겹치지 않게 한다.
float3 SkyCloudRotate(float3 p) {
    return float3(dot(p, float3(0.00, 0.80, 0.60)),
                  dot(p, float3(-0.80, 0.36, -0.48)),
                  dot(p, float3(-0.60, -0.48, 0.64)));
}

// p.z는 층 안의 상대 높이다. 윗부분이 작은 덩어리로 갈라지고 밑면은 완만하게 연결된다.
float SkyCloudBody(float3 p, float coverage) {
    const float shape = SkyCloudNoise(p * float3(0.76, 0.76, 0.92));
    const float billow = SkyCloudNoise(p * 2.12 + 8.7);
    const float edge = 0.29 * (1.0 - smoothstep(0.0, 0.19, p.z)) + 0.37 * p.z * p.z;
    return shape * 0.67 + billow * 0.33 - edge - (0.77 - 0.64 * coverage);
}

float SkyCloudMass(float3 p, float coverage, float detail, float fine) {
    float density = SkyCloudBody(p, coverage);
    if (density <= -0.13 * detail - 0.09 * fine) {
        return 0.0;
    }

    // 굵은 굴곡을 따라 작은 소용돌이의 좌표도 휜다. 같은 방향으로 격자선이 겹치지 않는다.
    const float3 rotated = SkyCloudRotate(p);
    const float3 fold = SkyCloudField(rotated * 4.65 + 1.27);
    density += detail * dot(fold, float3(0.14, 0.09, 0.05));
    [branch]
    if (fine > 0.0) {
        const float3 q = SkyCloudRotate(rotated.zxy) * 7.1 + fold * 0.64;
        density += fine * 0.115 * (SkyCloudNoise(q) - 0.5);
    }

    const float layer = smoothstep(0.0, 0.1, p.z) * smoothstep(0.0, 0.18, 1.0 - p.z);
    return smoothstep(0.0, 0.18, density) * layer;
}
