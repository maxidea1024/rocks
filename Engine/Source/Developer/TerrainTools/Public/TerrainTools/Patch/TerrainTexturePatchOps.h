#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Patch/TerrainTexturePatchRefusal.h>

namespace rocks {

class TerrainPaintLayerSource;
class World;

// 텍스처 패치(TerrainTexturePatch)에 지금의 땅을 담거나 패치를 칸에 맞춘다(Docs/Design/Terrain
// 15.9절 — UE Reinitialize Height, Reinitialize Weights, Snap To Landscape). 땅을 담은 패치는 그
// 자리의 지형을 바꾸지 않으므로, 옮기거나 감쇠를 주어 지형의 한 조각을 다른 곳에 찍는 데 쓴다.
//
// 조작 하나는 EditObjects 한 번(출처 Tool)이라 열린 Transaction이 기록하고 undo 한 번이 되돌린다.
// 지형은 다음 병합이 고친다. World의 게임 스레드에서 부르고, 부르는 동안 패치나 지형을 빌리고
// 있지 않아야 한다.
//
// 오류: 실패는 모두 원인 Error를 남긴다(patch가 World의 텍스처 패치가 아닌 것도 든다). 필드를
// 쓰다가 실패하면 일부만 바뀔 수 있어, Transaction을 연 쪽이 취소한다. 거절하면 패치는 그대로이고
// 로그를 남기지 않는다(까닭은 부르는 쪽이 알린다).
//
// 사용 예(산을 떠서 옆에 하나 더 놓기):
//   (void)TerrainTexturePatchOps::SnapToTerrain(world, patch);
//   auto refusal = TerrainTexturePatchOps::ReinitializeHeight(world, patch, paintLayers);
//   if (refusal && refusal.Value() == TerrainTexturePatchRefusal::None) { ... 패치를 옮긴다 ... }
class ROCKS_TERRAINTOOLS_API TerrainTexturePatchOps {
public:
    TerrainTexturePatchOps() = delete;

    // 이 패치를 섞기 바로 전의 높이를 새 내부 데이터에 담는다. 아래의 edit layer와 같은 layer에서
    // 앞선 패치가 든다. 높이의 소스는 Internal, alpha 소스는 None, 섞기는 AlphaBlend, 텍스처 변환은
    // 기본값이 된다. zeroHeightMeaning과 applyComponentZScale은 그대로이고 담는 값이 그것에 맞는다.
    //
    // 해상도는 TerrainTexturePatch::InitialResolution이고 한 변 TerrainPatchData::MaxSize까지다.
    // 감쇠가 0이고 SnapToTerrain으로 맞춘 패치면 땅이 그대로다. 아니면 bilinear로 읽은 만큼
    // 다르다. 자른 해상도, heightmap의 범위를 넘은 높이, 지형 밖에 놓인 자리는 Warning으로 알린다.
    //
    // 거절: Disabled, NotBound, TextureAsset, ZeroSize(높이에 scale Z를 곱하는데 0인 패치 포함).
    // paintLayers는 조작 동안만 쓴다.
    static Result<TerrainTexturePatchRefusal>
    ReinitializeHeight(World& world, ObjectHandle patch,
                       TerrainPaintLayerSource& paintLayers) noexcept;

    // 이 패치를 섞기 바로 전의 weight를 칠 layer마다 담는다. 정의 에셋이 있는 지형의 칠 layer마다
    // weight 패치를 새로 만들거나 다시 쓴다(같은 layer가 여럿이면 모두). 구멍은 지형의 목록에
    // 있거나 패치의 자리에 구멍이 있을 때다. 다시 쓴 것은 자기 alpha를 쓰지 않고 텍스처 변환이
    // 기본값이며 AlphaBlend로 섞는다. 패치 전체의 weight alpha 소스는 None이 된다. 소스가 텍스처
    // 에셋인 것은 Warning을 남기고 그대로 둔다. 해상도와 알림은 ReinitializeHeight와 같다.
    //
    // 거절: Disabled, NotBound, ZeroSize, NothingToStore.
    static Result<TerrainTexturePatchRefusal>
    ReinitializeWeights(World& world, ObjectHandle patch,
                        TerrainPaintLayerSource& paintLayers) noexcept;

    // 패치를 지형의 칸에 맞춘다: yaw를 지형에서 가장 가까운 90°로, 기울기를 지형의 것으로, 크기를
    // 칸 수의 정수(적어도 하나)로, 가운데를 정점이나 칸 가운데로 옮긴다. 높이는 그대로다. 꺼진
    // 패치도 맞춘다.
    //
    // 거절: NotBound(지형을 가리키지 않음 — edit layer는 보지 않는다), ZeroSize.
    static Result<TerrainTexturePatchRefusal> SnapToTerrain(World& world,
                                                            ObjectHandle patch) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
