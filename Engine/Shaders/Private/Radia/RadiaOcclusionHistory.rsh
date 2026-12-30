// 짧은 거리 AO를 픽셀의 해상도로 되돌리고, 지난 프레임의 값을 이웃의 범위로 자른다(Docs/Design/Renderer 37.5n절 7.2, UE
// StochasticLightingTileClassification.usf ComputeUpsampleWeights·LumenScreenProbeGatherTemporal.usf
// GetShortRangeAONeighborhood). 파라미터에서 radiaOcclusion과 RadiaProbeSurface.rsh의 것을 쓴다.
#pragma once

#include "/Engine/Private/Radia/RadiaOcclusionCommon.rsh"
#include "/Engine/Private/Radia/RadiaProbeSurface.rsh"

// 평면에서 벗어난 거리 ÷ 깊이의 제곱에 곱한다.
static const float RadiaOcclusionPlaneStrictness = 5000.0;
// 같은 표면이 없으면 화면에서 가까운 것을 쓴다. 그때의 무게와, 같은 표면이 있다고 보는 무게의 합이다.
static const float RadiaOcclusionFallbackShare = 1.0e-3;
static const float RadiaOcclusionReliable = 0.05;

struct RadiaOcclusionValue {
    // 열린 쪽의 방향 × 열린 비율이다.
    float3 open;
    // 이 픽셀과 같은 표면의 값이다.
    bool reliable;
    // 이웃의 평균과 자르는 폭이다. 폭이 음수면 자르지 않는다.
    float3 center;
    float3 extent;
};

// 픽셀의 표면과 texel이 본 표면이 같은 정도(0–1)다.
float RadiaOcclusionSameSurface(RadiaProbeSurface surface, RadiaProbeSurface other) {
    float same = 0.0;
    if (other.valid) {
        const float apart = dot(other.position - surface.position, surface.normal) / max(surface.depth, 1.0e-3);
        const float turned = saturate(1.0 - acos(saturate(dot(surface.normal, other.normal))));
        same = exp2(-RadiaOcclusionPlaneStrictness * apart * apart) * turned * turned;
    }

    return same;
}

RadiaOcclusionValue LoadRadiaOcclusion(uint2 pixel, RadiaProbeSurface surface) {
    RadiaOcclusionValue value;
    value.open = surface.normal;
    value.reliable = false;
    value.center = float3(0.0, 0.0, 0.0);
    value.extent = float3(-1.0, -1.0, -1.0);
    const int2 size = RadiaOcclusionSize();
    if (RadiaOcclusionFactor() == 1) {
        value.open = radiaOcclusion.Load(int3(int2(pixel), 0)).rgb;
        value.reliable = true;
    } else {
        const int2 corner = (int2(pixel) - 1) >> 1;
        float3 sum = float3(0.0, 0.0, 0.0);
        float total = 0.0;
        float trusted = 0.0;
        [unroll]
        for (uint tap = 0u; tap < 4u; ++tap) {
            const int2 texel = corner + int2(int(tap & 1u), int(tap >> 1u));
            if (all(texel >= 0) && all(texel < size)) {
                const int2 seen = RadiaOcclusionPixel(texel);
                const float2 apart = abs(float2(seen - int2(pixel)));
                const float closeness = saturate(1.0 - apart.x * 0.5) * saturate(1.0 - apart.y * 0.5);
                const float same = RadiaOcclusionSameSurface(surface, LoadRadiaProbeSurface(uint2(seen)));
                const float4 stored = radiaOcclusion.Load(int3(texel, 0));
                const float weight = closeness * (same + RadiaOcclusionFallbackShare) * stored.a;
                sum += stored.rgb * weight;
                total += weight;
                trusted += closeness * same * stored.a;
            }
        }

        value.open = total > 1.0e-6 ? sum / max(total, 1.0e-6) : surface.normal;
        value.reliable = trusted > RadiaOcclusionReliable;
    }

    const float clampScale = RadiaProbeRoot.probePreviousColor.y;
    if (clampScale > 0.0) {
        const int2 middle = RadiaOcclusionTexel(int2(pixel));
        float3 sum = float3(0.0, 0.0, 0.0);
        float3 squares = float3(0.0, 0.0, 0.0);
        float count = 0.0;
        [unroll]
        for (uint place = 0u; place < 9u; ++place) {
            const int2 texel = clamp(middle + int2(int(place % 3u), int(place / 3u)) - 1, int2(0, 0), size - 1);
            const float4 stored = radiaOcclusion.Load(int3(texel, 0));
            sum += stored.rgb * stored.a;
            squares += stored.rgb * stored.rgb * stored.a;
            count += stored.a;
        }

        if (count > 0.0) {
            value.center = sum / max(count, 1.0);
            const float3 variance = max(squares / max(count, 1.0) - value.center * value.center, 0.0);
            value.extent = sqrt(variance) * clampScale;
        }
    }

    return value;
}

// 지난 프레임의 값을 이웃의 범위로 자른다.
float3 ClampRadiaOcclusionHistory(float3 history, RadiaOcclusionValue value) {
    float3 result = history;
    if (value.extent.x >= 0.0) {
        result = clamp(history, value.center - value.extent, value.center + value.extent);
    }

    return result;
}
