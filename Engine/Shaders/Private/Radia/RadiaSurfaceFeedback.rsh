// surface cache 되먹임이다(Docs/Design/Renderer 37.5l절 — UE LumenSurfaceCacheFeedback). 화면 타일마다 픽셀 하나가, 읽은
// 카드의 자리와 읽고 싶었던 해상도를 판에 적는다. CPU 쪽은 Renderer/RadiaSurfaceFeedback.h다.
//
// include하기 전에 RadiaSurfaceSampling.rsh가 요구하는 것과 아래를 선언해야 한다:
//   ROCKS_IMAGE_FORMAT(rgba8) RWTexture2D<float4> radiaFeedbackTarget;    칸마다 texel 둘
//
// 사용 예:
//   if (RadiaWritesFeedback(threadId.xy, feedback)) {
//       WriteRadiaFeedback(threadId.xy, feedback, sum, pixelRadius, levelBias);
//   }
#pragma once

#include "/Engine/Private/Radia/RadiaSurfaceSampling.rsh"

// 카드 단계의 범위다(Renderer/RadiaCardLevel.h).
static const float RadiaFeedbackMinLevel = 3.0;
static const float RadiaFeedbackMaxLevel = 11.0;
// 표면을 거의 읽지 못한 광선은 적지 않는다.
static const float RadiaFeedbackMinWeight = 0.1;

// control = (타일 한 변의 픽셀 수(2의 거듭제곱, 0이면 적지 않는다), 이번 픽셀의 타일 안 x, y, 판에서 이 view의 첫 줄)이다.
bool RadiaWritesFeedback(uint2 pixel, uint4 control) {
    return control.x != 0u && all((pixel & (control.x - 1u)) == control.yz);
}

// radius는 맞은 자리에서 픽셀이 덮는 반지름(cm)이다.
void WriteRadiaFeedback(uint2 pixel, uint4 control, RadiaSurfaceSum sum, float radius, float levelBias) {
    if (sum.weight > RadiaFeedbackMinWeight) {
        const RadiaCardData card = LoadRadiaCard(sum.card);
        const float resolution = max(card.halfExtent.x, card.halfExtent.y) / max(radius, 1.0);
        const float level =
            clamp(log2(max(resolution, 1.0e-6)) + levelBias, RadiaFeedbackMinLevel, RadiaFeedbackMaxLevel);
        const uint2 tile = uint2(pixel.x / control.x, pixel.y / control.x + control.w);
        const float2 position = floor(min(sum.cardUv, 0.999999) * 256.0);
        radiaFeedbackTarget[uint2(tile.x * 2u, tile.y)] =
            float4(float(sum.card & 0xFFu), float((sum.card >> 8u) & 0xFFu), float((sum.card >> 16u) & 0xFFu),
                   floor(level)) *
            (1.0 / 255.0);
        radiaFeedbackTarget[uint2(tile.x * 2u + 1u, tile.y)] = float4(position, 0.0, 0.0) * (1.0 / 255.0);
    }
}
