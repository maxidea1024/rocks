// 주 대기 패스가 합성하는 적운층. 거리와 위치는 m, 소광은 1/m다.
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

// p.z는 층 안의 상대 높이다. 윗부분이 작은 덩어리로 갈라지고 밑면은 완만하게 연결된다.
float SkyCloudBody(float3 p, float coverage) {
    const float shape = SkyCloudNoise(p * float3(0.76, 0.76, 0.92));
    const float billow = SkyCloudNoise(p * 2.12 + 8.7);
    const float edge = 0.29 * (1.0 - smoothstep(0.0, 0.19, p.z)) + 0.37 * p.z * p.z;
    return shape * 0.67 + billow * 0.33 - edge - (0.77 - 0.64 * coverage);
}

// RGB는 누적 산란 휘도, A는 남은 투과율이다. 광선과 층, 실제 장면 깊이의 교집합만 적분한다.
float4 SkyCloudLayer(float3 ray, float sceneDistance) {
    const float4 clearSky = float4(0.0, 0.0, 0.0, 1.0);
    const float thickness = atmosphereCloudLayer.y * 0.01;
    const float coverage = saturate(atmosphereCloudLayer.z);
    const float extinction = atmosphereCloudLayer.w;
    const float3 camera = (cameraPositionHigh + cameraPositionLow) * 0.01;
    const float bottom = atmosphereCloudLayer.x * 0.01 - camera.z;
    const float invZ = (ray.z < 0.0 ? -1.0 : 1.0) / max(abs(ray.z), 1.0e-5);
    const float2 interval = float2(bottom, bottom + thickness) * invZ;
    const float start = max(0.0, min(interval.x, interval.y));
    const float layerEnd = min(max(interval.x, interval.y), 10.0 * thickness);
    const float end = min(layerEnd, sceneDistance);
    if (end <= start) {
        return clearSky;
    }

    // 뒤에 있는 물체가 바뀌어도 같은 위치를 표본으로 쓴다. 마지막 구간만 물체 앞에서 자른다.
    const float3 origin = float3(camera.xy - float2(0.94, 0.32) * time, -bottom) / thickness;
    const float3 sun = atmosphereLight0Direction.xyz;
    const float3 energy = atmosphereLight0Illuminance.xyz;
    const float3 ambient = energy * float3(0.022, 0.037, 0.059);
    const float mu = saturate(dot(sun, ray));
    const float3 sunlight = energy * (0.174 + 0.28 * pow(mu, 9.0)) * smoothstep(-0.1, 0.15, sun.z);
    const int steps = 16;
    const float stride = (layerEnd - start) / float(steps);
    // 얕은 시선에서 한 구간보다 작은 무늬를 적분하면 수평 띠가 생긴다. 진행 간격으로 대역을 제한한다.
    const float frequency = stride / thickness;
    const float detail = 1.0 - smoothstep(0.16, 0.39, frequency);
    const float fine = 1.0 - smoothstep(0.095, 0.28, frequency);
    float visibility = 1.0;
    float3 scattered = 0.0;
    [loop]
    for (int i = 0; i < steps; ++i) {
        const float begin = start + float(i) * stride;
        const float lengthM = min(stride, end - begin);
        if (lengthM <= 0.0) {
            break;
        }
        const float distanceM = begin + 0.5 * lengthM;
        const float3 p = origin + ray * (distanceM / thickness);
        float density = SkyCloudBody(p, coverage);
        if (density > -0.13 * detail - 0.09 * fine) {
            // 굵은 굴곡을 따라 작은 소용돌이의 좌표도 휜다. 같은 방향으로 격자선이 겹치지 않는다.
            const float3 fold = SkyCloudField(p * 5.38 + 1.27);
            density += detail * dot(fold, float3(0.14, 0.09, 0.05));
            [branch]
            if (fine > 0.0) {
                const float3 q = p.yzx * 12.9 + fold * 1.9;
                density += fine * (0.13 * (SkyCloudNoise(q) - 0.5) +
                                   0.065 * (SkyCloudNoise(q.zxy * 2.21) - 0.5));
            }

            const float layer = smoothstep(0.0, 0.1, p.z) * smoothstep(0.0, 0.18, 1.0 - p.z);
            const float fade = 1.0 - smoothstep(5.0, 10.0, distanceM / thickness);
            const float mass = smoothstep(0.0, 0.18, density) * layer * fade;
            if (mass > 0.0) {
                // 태양 방향의 두 구간에서 광학 두께를 근사한다.
                const float nearSun = saturate(SkyCloudBody(p + sun * 0.16, coverage) * 5.0);
                const float farSun = saturate(SkyCloudBody(p + sun * 0.45, coverage) * 5.0);
                const float lit = exp(-extinction * thickness * (nearSun * 0.34 + farSun * 0.46));
                const float3 source = ambient * (0.48 + p.z) + sunlight * (0.05 + 0.95 * lit);
                const float stepT = exp(-extinction * lengthM * mass);
                scattered += visibility * (1.0 - stepT) * source;
                visibility *= stepT;
                if (visibility < 0.012) {
                    break;
                }
            }
        }
    }

    return float4(scattered, visibility);
}
