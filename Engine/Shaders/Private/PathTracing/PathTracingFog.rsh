// 경로가 지나는 안개다(Docs/Design/RayScene 13.3절, UE Volume/PathTracingFog.ush). 카메라를 축으로 하는 원기둥 안의 두 층이고,
// 층마다 높이에 따라 옅어진다. 위치는 카메라에 상대적인 world(cm)다.
//
// 사용 예:
//   const PathFog fog = LoadPathFog(pathTracingVolumes);
//   const float2 span = PathFogSpan(fog, start, direction);               // 들어가고 나오는 거리
//   const float depth = PathFogDepth(fog, start, direction, span.x, span.y);
#pragma once

#include "/Engine/Shared/RaySceneLayout.h"

struct PathFog {
    // 층마다 기준 높이에서의 소멸 계수(1/cm), 그 높이, 1 cm마다 줄어드는 정도(2의 지수)다.
    float2 density;
    float2 height;
    float2 falloff;
    // 기준 높이 아래에서 밀도가 커지는 배수의 상한(2의 지수)이다.
    float densest;
    float phaseG;
    float3 albedo;
    float radiusSquared;
    float bottom;
    float top;
};

PathFog LoadPathFog(ByteAddressBuffer volumes) {
    const float4 first = asfloat(volumes.Load4(PathVolumeFogRow * 16u));
    const float4 second = asfloat(volumes.Load4(PathVolumeFogRow * 16u + 16u));
    const float4 third = asfloat(volumes.Load4(PathVolumeFogRow * 16u + 32u));
    const float2 fourth = asfloat(volumes.Load2(PathVolumeFogRow * 16u + 48u));
    PathFog fog;
    fog.density = first.xy;
    fog.height = first.zw;
    fog.falloff = second.xy;
    fog.densest = second.z;
    fog.phaseG = second.w;
    fog.albedo = third.xyz;
    fog.radiusSquared = third.w;
    fog.bottom = fourth.x;
    fog.top = fourth.y;
    return fog;
}

// 광선이 원기둥에 들어가고 나오는 거리다. 만나지 않으면 끝이 시작보다 작다.
float2 PathFogSpan(PathFog fog, float3 start, float3 direction) {
    const float2 none = float2(0.0, -1.0);
    // 축과 나란한 광선도 0으로 나누지 않는다.
    const float steepness = abs(direction.z) < 1.0e-7 ? 1.0e-7 : direction.z;
    const float2 slab = (float2(fog.bottom, fog.top) - start.z) / steepness;
    float2 span = float2(max(min(slab.x, slab.y), 0.0), max(slab.x, slab.y));
    const float across = dot(direction.xy, direction.xy);
    const float toward = dot(start.xy, direction.xy);
    const float outside = dot(start.xy, start.xy) - fog.radiusSquared;
    if (across > 1.0e-12) {
        const float inside = toward * toward - across * outside;
        const float reach = sqrt(max(inside, 0.0));
        span.x = max(span.x, (-toward - reach) / across);
        span.y = inside > 0.0 ? min(span.y, (-toward + reach) / across) : -1.0;
    } else if (outside > 0.0) {
        span = none;
    }

    return span.x < span.y ? span : none;
}

// 높이 z의 소멸 계수다. 아래로 갈수록 커지므로, 구간의 가장 낮은 높이의 값이 상한이다.
float PathFogExtinction(PathFog fog, float z) {
    const float2 scales = exp2(-max((z - fog.height) * fog.falloff, -fog.densest));
    return dot(fog.density, scales);
}

// 한 층의 광학적 두께다. from과 to는 구간의 두 끝에서 2의 지수이고 from <= to다.
float PathFogLayerDepth(float density, float densest, float from, float to, float along) {
    const float rise = to - from;
    const float level = rise > 1.0e-6 ? saturate((-densest - from) / rise) : (from < -densest ? 1.0 : 0.0);
    const float lowest = max(from, -densest);
    const float dropped = (max(to, -densest) - lowest) * 0.69314718;
    // 지수의 평균이다. 거의 고르면 급수로 구한다.
    const float mean = dropped > 0.01 ? (1.0 - exp(-dropped)) / dropped : 1.0 - dropped * (0.5 - dropped / 6.0);
    return density * along * (level * exp2(densest) + (1.0 - level) * exp2(-lowest) * mean);
}

float PathFogDepth(PathFog fog, float3 start, float3 direction, float from, float to) {
    const float2 first = (start.z + direction.z * from - fog.height) * fog.falloff;
    const float2 last = (start.z + direction.z * to - fog.height) * fog.falloff;
    const float2 low = min(first, last);
    const float2 high = max(first, last);
    return PathFogLayerDepth(fog.density.x, fog.densest, low.x, high.x, to - from) +
           PathFogLayerDepth(fog.density.y, fog.densest, low.y, high.y, to - from);
}
