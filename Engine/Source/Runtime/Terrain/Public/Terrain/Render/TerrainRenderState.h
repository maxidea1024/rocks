#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Terrain/Render/TerrainHeightmap.h>

namespace rocks {

// 지형 component가 렌더 장면에 보낸 상태다(Docs/Design/Terrain 3.10.2절 "보낸 상태"). component
// 자리가 새 heightmap으로 바뀌어도 옛 heightmap은 여기서 놓을 때까지 산다. proxy나 지형 색인이 먼저
// 사라져도 이 값만으로 되돌릴 수 있다.
struct TerrainRenderState {
    // 잡고 있는 heightmap이다(보내지 않았으면 null).
    SharedPtr<TerrainHeightmap> heightmap;
    // 렌더 장면의 component handle이다(보내지 않았으면 null).
    SlotHandle component{};
    // 보낸 렌더 연결 번호다(RenderTerrainScene::ConnectionSerial).
    uint64 connectionSerial = 0;
    // 들어간 LOD 그룹의 키(0이면 그룹 없음)와 그때 정한 격자 좌표다.
    uint32 lodGroupKey = 0;
    IntVec2 gridCoord{};

    bool IsSent() const noexcept {
        return !component.IsNull();
    }
};

} // namespace rocks
