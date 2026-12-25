// 가시화 Overview의 칸 테두리다(Docs/Design/Renderer 51.4.5절 PP1e2 — UE PostProcessVisualizeBuffer.usf MainPS, 선택색
// 투명). 칸 pixel shader(VisualizeBuffer)와 TSR 가시화 CS가 함께 쓴다. CPU 참조는 Renderer/PostVisualizeLocalExposure.h
// VisualizeBufferBorderDistance·VisualizeBufferBlendFactors다. PostProcess/PostCommon.rsh를 먼저 include한다.
#pragma once

// UE Border1·Border2다.
static const int VisualizeBufferBorder1 = 10;
static const int VisualizeBufferBorder2 = 8;

// 칸 안 픽셀(왼쪽 위 기준)의 (칸 색에 곱하는 값, 섞는 알파)다. 칸 안쪽 10 px 사각형까지 거리 d로 알파는 d ≤ 8이면 1,
// 그 밖은 1 − saturate((d − 8) × 0.5)이고 d > 10이면 0, 색 감쇠는 1 − saturate(d − 8)이다.
float2 VisualizeBufferTileBlend(int2 pixel, int2 tileSize) {
    const int2 border = int2(VisualizeBufferBorder1, VisualizeBufferBorder1);
    const float borderDistance = PostDistanceToRect(pixel, border, tileSize - 2 * border);
    const float borderFactor = saturate(borderDistance - float(VisualizeBufferBorder2));
    float alpha = 1.0 - saturate((borderDistance - float(VisualizeBufferBorder2)) * 0.5);
    alpha = lerp(alpha, 0.0, borderFactor);
    alpha = lerp(alpha, 0.0, saturate(borderDistance - float(VisualizeBufferBorder1)));
    return float2(1.0 - borderFactor, alpha);
}
