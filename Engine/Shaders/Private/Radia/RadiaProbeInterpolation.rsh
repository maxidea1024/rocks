// 화면의 한 점에 이웃 probe를 섞는 무게다(Docs/Design/Renderer 37.5m절 4·6, UE LumenScreenProbeGather.usf
// CalculateUpsampleInterpolationWeights). probe를 더 놓을지 정할 때와 픽셀에서 모을 때 같은 식을 쓴다.
#pragma once

#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"

// 무게의 합이 이보다 작으면 이웃 probe가 그 표면을 나타내지 못한다고 본다.
static const float RadiaProbeMinWeight = 0.01;
// 평면에서 벗어난 거리(깊이 대비)의 배율이다.
static const float RadiaProbePlaneScale = 10000.0;

// probe가 픽셀의 평면에서 벗어난 만큼 준다. probe는 (위치, 깊이)이고 깊이가 음수면 0이다.
float RadiaProbePlaneWeight(float4 probe, float3 position, float3 normal, float depth, float scale) {
    const float away = abs(dot(probe.xyz - position, normal)) / max(depth, 1.0e-3);
    return probe.w > 0.0 ? exp2(-scale * away * away) : 0.0;
}

// 픽셀을 둘러싼 타일 넷이다. 순서는 (0, 0), (1, 0), (0, 1), (1, 1)이다.
struct RadiaProbeCorners {
    uint2 tile;
    float4 weights;
};

RadiaProbeCorners LocateRadiaProbeCorners(float2 pixel) {
    const float spacing = float(RadiaProbeRoot.probeGrid.w);
    const float2 at = (pixel - float2(RadiaProbeRoot.probeTrace.yz)) / spacing;
    const float2 last = max(float2(RadiaProbeRoot.probeGrid.xy) - 2.0, 0.0);
    const float2 tile = clamp(floor(at), float2(0.0, 0.0), last);
    // probe 바로 위의 픽셀도 이웃을 조금 읽게 한 픽셀 넓힌다.
    const float2 fraction = (saturate(at - tile) * spacing + 1.0) / (spacing + 2.0);
    const float2 opposite = 1.0 - fraction;
    RadiaProbeCorners corners;
    corners.tile = uint2(tile);
    corners.weights = float4(opposite.x * opposite.y, fraction.x * opposite.y, opposite.x * fraction.y,
                             fraction.x * fraction.y);
    return corners;
}

uint2 RadiaProbeCornerTile(RadiaProbeCorners corners, uint corner) {
    return min(corners.tile + uint2(corner & 1u, corner >> 1u), RadiaProbeRoot.probeGrid.xy - 1u);
}

// 같은 타일에 더 놓은 probe의 화면 무게다.
float RadiaProbeExtraWeight(float2 offset) {
    return 1.0 - saturate(min(abs(offset.x), abs(offset.y)) / float(RadiaProbeRoot.probeGrid.w));
}
