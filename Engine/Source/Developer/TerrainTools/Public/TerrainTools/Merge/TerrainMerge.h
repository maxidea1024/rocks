#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <TerrainTools/Merge/TerrainHeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainNormalGrid.h>
#include <TerrainTools/Merge/TerrainWeightMergeLayer.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>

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
    // 한다(어기면 assert로 멈춘다 — 모든 빌드).
    static uint16 BlendHeight(uint16 previous, uint16 current, uint16 heightAlpha,
                              TerrainHeightBlendMode blendMode, float alpha) noexcept;

    // 보이고 alpha가 0이 아닌 layer를 아래부터 차례로 섞어 output에 쓴다(5.3절 2). 첫 layer 앞의
    // 값은 32768이다(섞을 layer가 없으면 output이 모두 32768). output은 어느 입력 평면과도 겹치면
    // 안 된다(먼저 32768로 채운다 — 제자리 병합 금지).
    // 실패: 섞는 layer의 평면 길이가 output과 다름·alpha 섞기 방식인데 heightAlpha 길이가 다름·
    // alpha가 [−1, 1] 밖(NaN 포함 — UE HeightmapAlpha 범위)·평면이 output과 겹침은
    // InvalidArgument(output은 바뀌지 않는다). 건너뛰는 layer는 보지 않는다.
    static Result<void> MergeHeights(Span<const TerrainHeightMergeLayer> layers,
                                     Span<uint16> output) noexcept;

    // 칠 layer weight를 병합해 최종 8 bit weight를 쓴다(5.3절 3 — UE MergeEditLayerPS·
    // PerformFinalWeightBlendingPS·PackWeightmapPS, LandscapeEditLayersWeightmaps.usf:140–420).
    // 보이는 edit layer를 아래부터 섞고(edit layer마다 16 bit 양자화, 첫 값 0), 모든 edit layer 뒤
    // FinalWeightBlending 칠 layer를 정규화한 뒤 8 bit로 바꾼다.
    //
    // paintLayers는 칠 layer 목록이다(순서가 합의 float 순서를 정한다). editLayers의 보이는 layer는
    // planes가 paintLayers와 같은 수여야 한다. output은 칠 layer마다 vertexCount개씩 paintLayers
    // 순서로 이어 둔다(칠 layer i의 정점 v는 output[i · vertexCount + v]).
    //
    // 사용 예(칠 layer 둘, 표준 edit layer 하나):
    //   const TerrainWeightMergePlane planes[2] = {{grass.weights.View()}, {rock.weights.View()}};
    //   TerrainWeightMergeLayer layer;
    //   layer.planes = Span<const TerrainWeightMergePlane>(planes);
    //   auto merged = TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
    //                                            Span<const TerrainWeightMergeLayer>(&layer, 1),
    //                                            vertexCount, output.View());
    //
    // 실패: 알 수 없는 칠 layer 섞기 방식(blendMethod)·output 길이가 칠 layer 수 × vertexCount가
    // 아님(곱이 넘침 포함)은 InvalidArgument다. 보이는 edit layer만 더 본다: planes 수가 다름·
    // 평면 길이가 0도 vertexCount도 아님·weights 없이 alpha만 있음·Replace에 weights가 없거나
    // alpha가 있음·알 수 없는 평면 섞기 방식·alpha가 [0, 1] 밖(NaN 포함 — UE WeightmapAlpha
    // 범위)·평면이 output과 겹침(제자리 병합)도 InvalidArgument다. 작업 공간 할당 실패는
    // OutOfMemory다. 실패하면 output은 바뀌지 않는다. 작업 공간은 Terrain 모듈
    // 할당기(TerrainAllocator)에서 칠 layer 수 × 512개의 16 bit 값(정점 256개 덩이의 앞 값·새
    // 값)만큼 잡는다. 정점 덩이마다 칠 layer 평면 단위로 섞는다(결과는 정점마다 섞는 것과 같다).
    static Result<void> MergeWeights(Span<const TerrainPaintLayerBlend> paintLayers,
                                     Span<const TerrainWeightMergeLayer> editLayers,
                                     usize vertexCount, Span<uint8> output) noexcept;

    // 칠 layer weight를 UE 선택 렌더처럼 병합해 8 bit로 쓴다(5.5절 TN2d2b2 — UE
    // SelectiveRenderEditLayersWeightmaps: 최종 정규화 FinalWeightBlending까지는 MergeWeights와
    // 같고, 16 bit로 묶은 값 w를 반올림 대신 w · 255 / 65535 내림으로 바꾼다 —
    // BlitWeightChannelsToUint8). edit layer Collapse가 두 layer를 보이게 넘겨 합친 값을 얻는다.
    // 입력·출력 배치·검사·오류·작업 공간은 MergeWeights와 같다(보이는 layer만 섞는다).
    //
    // 사용 예(아래 layer와 위 layer만 켜서 합치기):
    //   layers[0].visible = true;
    //   layers[1].visible = true;
    //   auto merged = TerrainMerge::MergeIntermediateWeights(blends.View(), layers.View(),
    //                                                        vertexCount, output.View());
    static Result<void> MergeIntermediateWeights(Span<const TerrainPaintLayerBlend> paintLayers,
                                                 Span<const TerrainWeightMergeLayer> editLayers,
                                                 usize vertexCount, Span<uint8> output) noexcept;

    // MergeWeights에서 마지막 단계인 FinalWeightBlending 정규화만 뺀 값이다(15.9절): editLayers
    // 뒤에 edit layer가 더 섞일 때 그것들이 받는 앞 값이다. 이 값을 AlphaBlend, alpha 1로 넣은 edit
    // layer는 editLayers를 대신한다(8 bit 반올림만큼 다르다). 정규화한 값을 넣으면 위에서 더 섞은
    // 뒤의 비가 달라진다. 입력·출력 배치·검사·오류·작업 공간은 MergeWeights와 같다.
    //
    // 사용 예(패치에 땅을 담기):
    //   auto merged = TerrainMerge::MergeUnfinishedWeights(blends.View(), below.View(),
    //                                                      vertexCount, output.View());
    static Result<void> MergeUnfinishedWeights(Span<const TerrainPaintLayerBlend> paintLayers,
                                               Span<const TerrainWeightMergeLayer> editLayers,
                                               usize vertexCount, Span<uint8> output) noexcept;

    // 정점 하나의 법선을 구한다(UE GenerateNormalsPS — LandscapeEditLayersHeightmaps.usf:165–238):
    // 둘레 여섯 삼각형(N0–N5) 가운데 세 표본이 모두 있는 것의 단위 법선을 N0부터 더해 정규화한다.
    // 위치는 지형 전체 정점 좌표의 texel 중심 X·Y((originX + x + 0.5) · scaleX, …)와
    // 높이 (h − 32768) · scaleZ / 128이다(UE ExtractSampleInfo — 원점은 Rocks가 지형에 고정한다).
    // scale은 크기만 쓴다: 결과는 늘 Z가 0 이상인 local 법선이고, 음수 scale은 그릴 때 local →
    // world 축이 뒤집는다. 계산은 32 bit float다. 쓸 삼각형이 하나도 없으면 (0, 0, 1)이다(한 변이
    // 정점 하나인 격자, 둘레 표본이 모두 없는 정점). 전제(검사하지 않는다 — ComputeNormals가
    // 검사한다): 격자 평면 길이가 width × height, scale을 float로 바꾼 값이 유한하고 X·Y가 0이
    // 아님, x·y가 격자 안, 그 정점의 표본이 있음, originX + width − 1·originY + height − 1이 int32
    // 안.
    static Vec3 ComputeNormal(const TerrainNormalGrid& grid, int32 x, int32 y) noexcept;

    // 격자 안 사각형 [x0, x0 + width) × [y0, y0 + height)의 정점 법선을 X·Y byte로 쓴다(5.3절 4 —
    // (n + 1) / 2를 floor(v · 255 + 0.5)로, render target unorm 쓰기). 출력은 사각형 크기의 행 우선
    // 평면이다. 표본이 없는 정점은 기본 법선 byte 127·127을 쓴다. 실패: 격자 평면 길이가 width ×
    // height와 다름·사각형이 격자 밖·출력 길이가 다름·scale을 float로 바꾼 값이 유한하지 않거나
    // X·Y가 0임·원점에 (격자 크기 − 1)을 더하면 int32를 넘음은 InvalidArgument.
    static Result<void> ComputeNormals(const TerrainNormalGrid& grid, int32 x0, int32 y0,
                                       int32 width, int32 height, Span<uint8> normalX,
                                       Span<uint8> normalY) noexcept;

    // 법선 성분 하나(−1–1)를 unorm 8 bit로 바꾼다(floor(((v + 1) / 2) · 255 + 0.5), 0–255로 자름).
    // NaN은 0이다(D3D float → UNORM 규칙).
    static uint8 EncodeNormalComponent(float component) noexcept;
};

} // namespace rocks
