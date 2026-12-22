#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostLocalExposure.h>

// 지역 노출 가시화(Docs/Design/Renderer 51.4.5절 PP1e2 — UE PostProcessVisualizeLocalExposure.cpp·
// PostProcessVisualizeBuffer.cpp)의 방식·Overview 칸 배치·칸 테두리 식이다. 사슬(PostChainGpu)이
// 칸을 그리고 이름 글자를 canvas 목록에 넣으며, self-test CPU 참조가 같은 식을 쓴다.
//
// 사용 예(Overview — 칸마다 같은 PS를 칸 텍스처 크기로 그린 뒤 섞고 이름을 쓴다):
//   render::LocalExposureOverviewTile tiles[render::LocalExposureOverviewMaxTiles];
//   const uint32 count = render::LocalExposureOverviewTiles(local.fusion, tiles);
//   render::PostCanvasText labels;
//   render::AddLocalExposureOverviewLabels(labels, renderSize, local);
namespace rocks::render {

// 가시화 방식이다(UE r.LocalExposure.VisualizationMode — EVisualizeId).
enum class LocalExposureVisualizationMode : uint8 {
    Overview = 0,
    LocalExposure = 1,
    Thresholds = 2,
    BaseLuminance = 3,
    DetailLuminance = 4,
    ValidLookup = 5,
    FusionBase = 6,
    FusionShadows = 7,
    FusionHighlights = 8,
    FusionWeights = 9,
};

inline constexpr int32 LocalExposureVisualizationModeCount = 10;
// Thresholds 방식의 사선 무늬 주기(UE DiagonalStripesPattern Thickness 32 px)와 grid 유효 가중
// 하한(UE ValidLookup 0.001 — LocalExposureGridMinWeight와 같은 값)이다.
inline constexpr double LocalExposureVisualizeStripePeriod = 32.0;
// Overview 칸 격자(UE MaxTilesX·MaxTilesY 4)와 칸 수 상한(Fusion 여섯)이다.
inline constexpr int32 VisualizeBufferTilesPerSide = 4;
inline constexpr uint32 LocalExposureOverviewMaxTiles = 6;
// 칸 테두리(UE PostProcessVisualizeBuffer.usf Border1 10·Border2 8 — 칸 안쪽 Border1 사각형까지 거리
// d로 d > Border2면 흐려지고 d > Border1이면 투명)다.
inline constexpr int32 VisualizeBufferBorderInset = 10;
inline constexpr int32 VisualizeBufferBorderFade = 8;
// 칸 이름 위치(UE TileLabel — x = 8 + tx × 폭, y = (ty + 1) × 높이 − 19)와 색(노랑)이다.
inline constexpr int32 VisualizeBufferLabelX = 8;
inline constexpr int32 VisualizeBufferLabelRise = 19;
inline constexpr LinearColor VisualizeBufferLabelColor{1.0f, 1.0f, 0.0f, 1.0f};

// 칸 하나(UE Tiles[4 × ty + tx])다.
struct LocalExposureOverviewTile {
    uint32 index = 0;
    LocalExposureVisualizationMode mode = LocalExposureVisualizationMode::LocalExposure;
};

// CVar 값을 방식으로 자른다(UE FMath::Clamp(값, 0, MAX − 1)).
//   ClampLocalExposureVisualizationMode(12) == LocalExposureVisualizationMode::FusionWeights
ROCKS_RENDERER_API LocalExposureVisualizationMode
ClampLocalExposureVisualizationMode(int32 value) noexcept;

// Overview 칸 목록이다(UE 순서): 칸 0 = LocalExposure, 칸 3 = Thresholds, Fusion이면 칸 12–15 =
// FusionShadows·FusionBase·FusionHighlights·FusionWeights, 아니면 칸 12·13 = BaseLuminance·
// DetailLuminance. 쓴 칸 수를 돌려준다(out이 작으면 앞쪽만).
ROCKS_RENDERER_API uint32 LocalExposureOverviewTiles(bool fusion,
                                                     Span<LocalExposureOverviewTile> out) noexcept;

// 칸 텍스처 크기(UE DivideAndRoundUp(render 크기, 4))와 칸 그리기 크기(UE 출력 사각형 ÷ 4 버림)다.
ROCKS_RENDERER_API IntVec2 LocalExposureOverviewTileTextureSize(IntVec2 renderSize) noexcept;
ROCKS_RENDERER_API IntVec2 VisualizeBufferTileSize(IntVec2 outputSize) noexcept;

// 칸 이름 글자를 넣는다(UE Labels — "Local Exposure (H=%.2f / S=%.2f)"(대비 둘 — Fusion이면 노출
// 배율), "Thresholds (H=%.2f / S=%.2f)", Fusion "Shadows"·"Base"·"Highlights"·"Weights", 아니면
// "Base Luminance"·"Detail Luminance"). 값은 float로 바꾼 뒤 C printf %.2f와 같은 10진
// 반올림이다. 넣은 줄 수를 돌려준다.
ROCKS_RENDERER_API uint32 AddLocalExposureOverviewLabels(PostCanvasText& canvas,
                                                         IntVec2 outputSize,
                                                         const LocalExposureParameters& local) noexcept;

// 칸 안 픽셀(칸 왼쪽 위 기준)의 테두리 거리다(UE ComputeDistanceToRect — 칸 안쪽 Border1 사각형까지
// 유클리드 거리, 안이면 0).
ROCKS_RENDERER_API double VisualizeBufferBorderDistance(IntVec2 pixel, IntVec2 tileSize) noexcept;

// 칸 섞기 값이다(UE PostProcessVisualizeBuffer.usf — 선택색 투명, InvGamma 1): colorScale은 칸 색에
// 곱하는 값(1 − saturate(d − 8)), alpha는 섞는 알파다.
ROCKS_RENDERER_API void VisualizeBufferBlendFactors(double distance, double& colorScale,
                                                    double& alpha) noexcept;

} // namespace rocks::render
