#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component 하나에 붙은 edit layer 하나의 데이터다(Docs/Design/Terrain 2.3절 `layers[i]`·5.2절).
// edit layer 객체(TerrainEditLayer, TN2)와 layerGuid로 이어진다. 평면은 component 정점 V개
// (V = (CSQ + 1)²)를 행 우선(y 바깥, x 안)으로 둔다.
//
// - heights: 그 layer의 16 bit 높이. 표준·spline layer는 상대값이라 32768이 "변화 없음"이다(5.2절).
// - heightAlpha: 비어 있으면 없음. 있으면 상위 14 bit alpha·하위 2 bit 섞기 표지이고(UE
//   PackHeightAlpha — LandscapeCommon.ush:43–60) alpha 섞기 layer만 쓴다.
// - weights: 이 layer가 칠한 칠 layer마다 한 칸(layerInfo가 겹치지 않는다).
//
// 에디터 데이터 빌드에만 있다.
struct ROCKS_TERRAIN_API TerrainEditLayerData {
    Guid layerGuid;
    Array<uint16> heights{TerrainAllocator()};
    Array<uint16> heightAlpha{TerrainAllocator()};
    Array<TerrainEditLayerWeights> weights{TerrainAllocator()};

    // layerInfo의 weight 평면을 찾는다. 없으면 nullptr다. 포인터는 weights를 바꾸기 전까지
    // 유효하다.
    TerrainEditLayerWeights* FindWeights(const AssetId& layerInfo) noexcept;
    const TerrainEditLayerWeights* FindWeights(const AssetId& layerInfo) const noexcept;

    // layerInfo weight 평면의 weights 자리다. 없으면 weights 길이다(쓰기가 붙일 자리 —
    // Docs/Design/Terrain 5.7절 TN2d4 기록의 planeIndex). 예:
    //   const usize index = layer.FindWeightsIndex(rockInfo);
    usize FindWeightsIndex(const AssetId& layerInfo) const noexcept;

    // layerInfo의 weight 평면을 정점 vertexCount개의 0으로 더한다(alpha 없음). vertexCount는 이
    // layer를 가진 component의 정점 수(TerrainComponentEditData::VertexCount())여야 한다 — 이
    // 객체는 component 크기를 모르므로 다른 값은 여기서 잡지 못하고 component Validate가
    // InvalidArgument로 거른다. 실패: null layerInfo·vertexCount 0은 InvalidArgument, 이미 있으면
    // AlreadyExists, 할당 실패는 OutOfMemory. 포인터는 weights를 바꾸기 전까지 유효하다.
    Result<TerrainEditLayerWeights*> TryAddWeights(const AssetId& layerInfo,
                                                   usize vertexCount) noexcept;

    // TryAddWeights와 같지만 weights의 index 자리에 넣는다(Docs/Design/Terrain 5.7절 TN2d4 — 쓰기가
    // 모두 0이 된 평면을 그 자리에서 뺀 것을 undo가 같은 자리에 되살린다). index는 0 – weights
    // 길이이고, 넘으면 InvalidArgument다. 나머지 실패는 TryAddWeights와 같다. 예:
    //   auto revived = layer.TryInsertWeights(1, rockInfo, component.VertexCount());
    Result<TerrainEditLayerWeights*> TryInsertWeights(usize index, const AssetId& layerInfo,
                                                      usize vertexCount) noexcept;

    // 모든 평면을 새 저장소로 깊게 복사한다(Docs/Design/Terrain 5.5절 TN2d2 — layer 항목 기록을
    // 남기는 sink가 뺀 항목을 쥘 때). 실패: 할당 실패 OutOfMemory. 예:
    //   auto kept = removed.TryClone();
    Result<TerrainEditLayerData> TryClone() const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
