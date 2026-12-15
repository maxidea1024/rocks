#include "/Engine/Private/Sky/CloudCoordinates.rsh"
#include "/Engine/Private/Sky/CloudDensity.rsh"

// 풍속을 뺀 월드 좌표에서 축에 수직인 평면과 광선의 교점을 쓴다. 카메라를 광선 방향으로
// 옮겨도 구름 안의 표본은 움직이지 않는다. 경계에서는 실제로 지나간 구간만 적분한다.
float4 SkyCloudIntegrate(float3 origin, float3 ray, float start, float end, float spacing,
                         float axisOrigin, float axisDirection, float3 sunlight, float3 ambient,
                         out float moment) {
    const float thickness = atmosphereCloudLayer.y * 0.01;
    const float coverage = saturate(atmosphereCloudLayer.z);
    const float extinction = atmosphereCloudLayer.w;
    const float3 sun = atmosphereLight0Direction.xyz;
    const float stride = spacing / abs(axisDirection);
    // 가장 작은 무늬도 시선 방향으로 충분히 표본화되는 범위에서만 사용한다.
    const float fineResponse = 1.0 - smoothstep(0.42, 0.86, stride * 7.1 / thickness);
    const float entry = (axisOrigin * thickness + axisDirection * start) * sign(axisDirection);
    const float first = start - frac(entry / spacing) * stride;
    const int steps = int(ceil((end - first) / stride));
    moment = 0.0;
    float visibility = 1.0;
    float3 scattered = 0.0;
    [loop]
    for (int i = 0; i < steps; ++i) {
        const float segment = first + float(i) * stride;
        const float begin = max(segment, start);
        const float lengthM = min(segment + stride, end) - begin;
        // 경계에서 반올림된 첫 구간의 길이가 0이어도 나머지 광선은 계속 적분한다.
        if (lengthM <= 0.0) {
            continue;
        }
        const float middle = begin + 0.5 * lengthM;
        const float distanceInLayers = middle / thickness;
        const float3 center = origin + ray * distanceInLayers;
        // 원거리에서는 간격보다 작은 고주파 난류부터 부드럽게 제거한다.
        const float fade = 1.0 - smoothstep(5.0, 10.0, distanceInLayers);
        const float detail = 1.0 - smoothstep(5.0, 9.0, distanceInLayers);
        const float fine = fineResponse * (1.0 - smoothstep(3.0, 7.0, distanceInLayers));
        // 밑면의 좁은 밀도 변화가 적분 평면을 따라 줄무늬로 남지 않도록 실제 구간의
        // 가우스 두 점(중점 ± 길이 / √12)을 쓴다. 밑면 위에서는 두 점을 중점으로 모은다.
        const float offsetM = lengthM * 0.288675135 * (1.0 - smoothstep(0.20, 0.32, center.z));
        const float3 offset = ray * (offsetM / thickness);
        float mass = SkyCloudMass(center - offset, coverage, detail, fine);
        float bias = 0.0;
        [branch]
        if (offsetM > 0.0) {
            const float farMass = SkyCloudMass(center + offset, coverage, detail, fine);
            bias = (farMass - mass) / max(farMass + mass, 1.0e-6);
            mass = 0.5 * (mass + farMass);
        }
        mass *= fade;
        if (mass > 0.0) {
            // 두 점의 밀도 중심에서 조명을 한 번만 계산하고 재투영 거리에도 같은 점을 쓴다.
            const float3 p = center + offset * bias;
            const float distanceM = middle + offsetM * bias;
            // 태양 방향의 두 구간에서 광학 두께를 근사한다.
            const float nearSun = saturate(SkyCloudBody(p + sun * 0.16, coverage) * 5.0);
            const float farSun = saturate(SkyCloudBody(p + sun * 0.45, coverage) * 5.0);
            const float lit = exp(-extinction * thickness * (nearSun * 0.34 + farSun * 0.46));
            const float3 source = ambient * (0.48 + p.z) + sunlight * (0.05 + 0.95 * lit);
            const float stepT = exp(-extinction * lengthM * mass);
            const float weight = visibility * (1.0 - stepT);
            scattered += weight * source;
            moment += weight * distanceM;
            visibility *= stepT;
            if (visibility < 0.012) {
                break;
            }
        }
    }

    return float4(scattered, visibility);
}

// RGB는 누적 산란 휘도, A는 남은 투과율이다. 평균 산란 거리는 다음 프레임의 재투영에 쓴다.
float4 SkyCloudLayer(float3 ray, float sceneDistance, out float meanDistance) {
    meanDistance = 0.0;
    const float4 clearSky = float4(0.0, 0.0, 0.0, 1.0);
    const float thickness = atmosphereCloudLayer.y * 0.01;
    const float3 camera = CloudCameraMeters();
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
    const float3 origin = float3(camera.xy, -bottom) / thickness;
    const float3 sun = atmosphereLight0Direction.xyz;
    const float3 energy = atmosphereLight0Illuminance.xyz;
    const float3 ambient = energy * float3(0.022, 0.037, 0.059);
    const float mu = saturate(dot(sun, ray));
    const float3 sunlight = energy * (0.174 + 0.28 * pow(mu, 9.0)) * smoothstep(-0.1, 0.15, sun.z);

    // 가장 정면인 축으로 진행한다. 두 축의 기울기가 비슷할 때는 적분 결과를 연속적으로
    // 섞어 방향 전환 시의 이음매를 막는다. 수평선에서도 표본 간격은 최대 √3 배다.
    const float3 alignment = abs(ray);
    const float largest = max(alignment.x, max(alignment.y, alignment.z));
    const float3 weights = smoothstep(0.90, 1.0, alignment / largest);
    const float spacing = 0.060 * thickness;
    float4 integrated = 0.0;
    float firstMoment = 0.0;
    [loop]
    for (int axis = 0; axis < 3; ++axis) {
        if (weights[axis] > 0.0) {
            float moment;
            const float4 cloud = SkyCloudIntegrate(origin, ray, start, end, spacing, origin[axis],
                                                   ray[axis], sunlight, ambient, moment);
            integrated += weights[axis] * cloud;
            firstMoment += weights[axis] * moment;
        }
    }
    const float sum = weights.x + weights.y + weights.z;
    meanDistance = firstMoment / max(sum - integrated.a, 1.0e-5);
    return integrated / sum;
}
