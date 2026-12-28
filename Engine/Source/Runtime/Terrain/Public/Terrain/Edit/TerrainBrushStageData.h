#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Terrain/Edit/TerrainBrushStageWeights.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>

namespace rocks {

// edit layer 하나의 스크립트 brush들이 component 하나에 낸 결과다(Docs/Design/Terrain 18.5절).
// 병합은 이 값을 그 layer 바로 뒤의 layer 하나처럼 넣는다. GPU가 필요 없다. 입력은 그 layer의
// 데이터까지 병합한 값이고, 출력은 그 layer의 마지막 brush의 결과다.
//
// 배열은 layer의 GUID 순서(Less)로 두고 겹치지 않는다. 에디터 데이터 빌드에만 있다.
struct TerrainBrushStageData {
    Guid layer;
    // 그 종류의 결과를 만든 brush들의 상태 해시다(18.7절). 0이면 결과가 없다: 그 종류를 바꾸지 않는
    // 단이거나, 아직 한 번도 성공하지 못했다.
    ContentHash heightState;
    ContentHash weightState;
    // 결과를 만든 입력 높이의 해시다.
    ContentHash heightInput;
    // brush가 낸 높이다. 입력과 모두 같으면 비었다.
    Array<uint16> heights{TerrainAllocator()};
    // 결과를 만든 입력이다. 저장하지 않는다. 비었으면 모른다.
    Array<uint16> inputHeights{TerrainAllocator()};
    // 결과가 있는 칠 layer다(layerInfo가 겹치지 않는다).
    Array<TerrainBrushStageWeights> weights{TerrainAllocator()};
    // 입력이 달라져 낡은 종류다. 병합이 정한다.
    TerrainMergeKind staleInputs = TerrainMergeKind::None;
    // brush가 달라져 낡은 종류다. brush를 그리는 에디터가 정한다. 둘은 따로 저장한다: 다시 연 뒤
    // 입력이 낡은 것을 brush의 상태만 보고 풀지 않는다.
    TerrainMergeKind staleStates = TerrainMergeKind::None;

    // 낡은 종류다. None이 아닌 component는 쿠킹하지 않는다.
    constexpr TerrainMergeKind StaleKinds() const noexcept {
        return staleInputs | staleStates;
    }

    // 남길 내용이 없는 행인지다.
    bool IsEmpty() const noexcept {
        return heightState == ContentHash{} && weightState == ContentHash{} &&
               StaleKinds() == TerrainMergeKind::None;
    }

    const TerrainBrushStageWeights* FindWeights(const AssetId& layerInfo) const noexcept {
        for (const TerrainBrushStageWeights& entry : weights) {
            if (entry.layerInfo == layerInfo) {
                return &entry;
            }
        }

        return nullptr;
    }

    static bool Less(const TerrainBrushStageData& left,
                     const TerrainBrushStageData& right) noexcept {
        return GuidLess(left.layer, right.layer);
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
