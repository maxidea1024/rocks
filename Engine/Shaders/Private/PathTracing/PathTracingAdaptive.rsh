// 픽셀이 더 쏘아야 하는가를 정한다(Docs/Design/RayScene 11.4절, UE PathTracingAdaptiveUtils.ush).
//
// 이력의 통계(pathTracingHistoryStats, RGBA32F)는 (노출을 곱하지 않은 휘도의 평균, 그 제곱의 평균, 표본 수, 배경의 투과의
// 분산)이고 거친 mip은 PathTracingStatsReduce.rsf가 만든다. include하기 전에 ViewConstants, PathTracingParameters,
// PathTracingConstants를 선언해야 한다.
#pragma once

#include "/Engine/Private/PathTracing/PathTracingCommon.rsh"

// 밉마다 둘레를 이만큼 본다. 드물게 밝은 표본을 놓친 픽셀이 혼자 쉬지 않게 한다.
static const int PathStatsRadius = 2;

// 톤매핑 (6x ÷ (6x + 1))²의 기울기다. 노출을 곱한 밝기의 오차에 곱하면 눈에 보이는 오차가 된다.
float PathToneSlope(float exposed) {
    const float base = 6.0 * exposed + 1.0;
    return 72.0 * exposed / (base * base * base);
}

// 문턱에 이르는 데 필요한 표본 수 ÷ 지금 표본 수다. 배경은 밝기를 모르므로 노출을 곱해 1인 것으로 본다. area는 이 텍셀의
// 픽셀 수라서, 거친 mip에서는 픽셀 하나의 표본 수로 돌아간다.
float PathStatsNeed(float4 stats, float area) {
    const float slope = PathToneSlope(stats.x * preExposure) * preExposure;
    const float spread = abs(stats.y - stats.x * stats.x);
    const float behind = PathToneSlope(1.0);
    const float variance = (spread * slope * slope + stats.w * behind * behind) / stats.z;
    const float threshold = PathTracingRoot.pathTracingAdaptive.x;
    return (1.0 + variance / (threshold * threshold)) / stats.z * area;
}

bool PathPixelRests(uint2 pixel) {
    bool rests = false;
    [branch]
    if (PathTracingHas(PathTracingAdaptive) && PathTracingSampleOf(pixel) >= PathTracingAdaptiveSamples) {
        uint2 size;
        uint levels;
        pathTracingHistoryStats.GetDimensions(0u, size.x, size.y, levels);
        float need = 0.0;
        [loop]
        for (uint level = 0u; level < levels; ++level) {
            const uint2 levelSize = max(size >> level, uint2(1u, 1u));
            const float2 scale = float2(size) / float2(levelSize);
            const int2 center = int2((float2(pixel) + 0.5) / scale);
            [loop]
            for (int y = -PathStatsRadius; y <= PathStatsRadius; ++y) {
                [loop]
                for (int x = -PathStatsRadius; x <= PathStatsRadius; ++x) {
                    const int2 place = center + int2(x, y);
                    if (all(place >= int2(0, 0)) && all(place < int2(levelSize))) {
                        const float4 stats = pathTracingHistoryStats.Load(int3(place, (int)level));
                        need = max(need, PathStatsNeed(stats, scale.x * scale.y));
                    }
                }
            }
        }

        rests = need <= 1.0;
    }

    return rests;
}
