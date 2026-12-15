#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <TerrainTools/Merge/TerrainHeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainNormalGrid.h>

namespace rocks {

// edit layer CPU 병합이다(Docs/Design/Terrain 5.3절, TND9 — UE 5.8 batched merge 셰이더의 식을
// 그대로 옮긴다). 에디터·쿠커·commandlet이 같은 함수를 쓴다. 같은 입력이면 늘 같은 결과 byte다.
//
// 사용 예(component 하나, layer 둘):
//   TerrainHeightMergeLayer layers[2];
//   layers[0].heights = base.heights.View();                    // 표준 layer — Additive
//   layers[1].heights = spline.heights.View();                  // spline layer
//   layers[1].heightAlpha = spline.heightAlpha.View();
//   layers[1].blendMode = TerrainHeightBlendMode::LegacyAlphaBlend;
//   if (auto merged = TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
//                                                edit.merged.heights.View()); !merged) { ... }
//
// 병행: 함수는 상태가 없다. 서로 다른 출력에는 여러 스레드에서 동시에 불러도 된다.
struct ROCKS_TERRAINTOOLS_API TerrainMerge {
    // 높이 하나를 섞는다(UE MergeEditLayerPS 한 texel — LandscapeEditLayersHeightmaps.usf:99–158).
    // previous는 앞 layer들의 병합 값, current는 이 layer 값, heightAlpha는 이 layer
    // alpha·표지(Additive면 읽지 않는다), alpha는 edit layer 높이 alpha다. 결과는 32768을 더해 [0,
    // 65535]로 자르고 반올림한 16 bit 값이다(layer마다 양자화 — UE PackHeight). alpha는 유한해야
    // 한다(Debug assert).
    static uint16 BlendHeight(uint16 previous, uint16 current, uint16 heightAlpha,
                              TerrainHeightBlendMode blendMode, float alpha) noexcept;

    // 보이는 layer를 아래부터 차례로 섞어 output에 쓴다(5.3절 2). 첫 layer 앞의 값은
    // 32768이다(보이는 layer가 없으면 output이 모두 32768). 실패: 평면 길이가 output과 다름·alpha
    // 섞기 방식인데 heightAlpha 길이가 다름·유한하지 않은 alpha는 InvalidArgument(output은 바뀌지
    // 않는다).
    static Result<void> MergeHeights(Span<const TerrainHeightMergeLayer> layers,
                                     Span<uint16> output) noexcept;

    // 정점 하나의 법선을 구한다(UE GenerateNormalsPS — LandscapeEditLayersHeightmaps.usf:165–238):
    // 둘레 여섯 삼각형(N0–N5) 가운데 세 표본이 모두 있는 것의 단위 법선을 N0부터 더해 정규화한다.
    // 위치는 texel 중심 X·Y((x + 0.5) · scaleX, (y + 0.5) · scaleY)와
    // 높이 (h − 32768) · scaleZ / 128이다(UE ExtractSampleInfo).
    // 계산은 32 bit float다. x·y는 격자 안이어야 하고 그 정점의 표본은 있어야 한다.
    // 쓸 삼각형이 하나도 없으면(한 변이 정점 하나인 퇴화 격자) (0, 0, 1)이다.
    static Vec3 ComputeNormal(const TerrainNormalGrid& grid, int32 x, int32 y) noexcept;

    // 격자 안 사각형 [x0, x0 + width) × [y0, y0 + height)의 정점 법선을 X·Y byte로 쓴다(5.3절 4 —
    // (n + 1) / 2를 floor(v · 255 + 0.5)로, render target unorm 쓰기). 출력은 사각형 크기의 행 우선
    // 평면이다. 표본이 없는 정점은 기본 법선 byte 127·127을 쓴다. 실패: 격자 평면 길이가 width ×
    // height와 다름·사각형이 격자 밖·출력 길이가 다름·scale이 유한하지 않거나 X·Y가 0 이하면
    // InvalidArgument.
    static Result<void> ComputeNormals(const TerrainNormalGrid& grid, int32 x0, int32 y0,
                                       int32 width, int32 height, Span<uint8> normalX,
                                       Span<uint8> normalY) noexcept;

    // 법선 성분 하나(−1–1)를 unorm 8 bit로 바꾼다(floor(((v + 1) / 2) · 255 + 0.5), 0–255로 자름).
    static uint8 EncodeNormalComponent(float component) noexcept;
};

} // namespace rocks
